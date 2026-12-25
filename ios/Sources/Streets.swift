import CoreLocation
import Foundation

/// Pedidos aos servidores publicos do OpenStreetMap, com cache em disco.
enum MapServer {
    static let session: URLSession = {
        let c = URLSessionConfiguration.default
        c.urlCache = URLCache(memoryCapacity: 4 << 20, diskCapacity: 60 << 20)
        c.timeoutIntervalForRequest = 15
        c.httpAdditionalHeaders = ["User-Agent": "MotoNav/1.0 (projeto pessoal, visor para mota)"]
        return URLSession(configuration: c)
    }()

    /// A resposta chega numa thread de fundo. Em caso de falha, data = nil e error diz porque.
    static func load(_ rq: URLRequest, done: @escaping (Data?, String?) -> Void) {
        session.dataTask(with: rq) { data, response, error in
            if let error { return done(nil, error.localizedDescription) }
            let code = (response as? HTTPURLResponse)?.statusCode ?? 0
            guard code == 200, let data else { return done(nil, "o serviço de mapas recusou o pedido (HTTP \(code))") }
            done(data, nil)
        }.resume()
    }
}

/// Le as linhas de uma camada de um mapa vetorial (formato MVT).
enum VectorTile {
    struct Broken: Error {}

    /// Um bloco protobuf: avanca campo a campo.
    private struct Buf {
        let b: [UInt8]
        var p: Int
        let end: Int
        var field = 0
        var wire = 0

        init(_ b: [UInt8], _ p: Int, _ end: Int) throws {
            guard p >= 0, end >= p, end <= b.count else { throw Broken() }
            self.b = b
            self.p = p
            self.end = end
        }

        mutating func varint() throws -> UInt64 {
            var r: UInt64 = 0
            var shift: UInt64 = 0
            while shift < 64 {
                guard p < end else { throw Broken() }
                let c = b[p]
                p += 1
                r |= UInt64(c & 0x7F) << shift
                if c < 0x80 { return r }
                shift += 7
            }
            throw Broken()
        }

        mutating func next() throws -> Bool {
            if p >= end { return false }
            let k = try varint()
            field = Int(truncatingIfNeeded: k >> 3)
            wire = Int(k & 7)
            return true
        }

        mutating func sub() throws -> Buf {
            let n = try varint()
            guard n <= UInt64(end - p) else { throw Broken() }
            let r = try Buf(b, p, p + Int(n))
            p += Int(n)
            return r
        }

        mutating func text() throws -> String {
            let s = try sub()
            return String(decoding: b[s.p..<s.end], as: UTF8.self)
        }

        mutating func skip() throws {
            switch wire {
            case 0: _ = try varint()
            case 1: p += 8
            case 2: _ = try sub()
            case 5: p += 4
            default: throw Broken()
            }
        }
    }

    /// x e y vao de 0 a 1 dentro do quadrado.
    static func lines(_ data: Data, layer: String, key: String) throws -> [(kind: String, points: [(x: Double, y: Double)])] {
        let bytes = [UInt8](data)
        var out: [(kind: String, points: [(x: Double, y: Double)])] = []
        var t = try Buf(bytes, 0, bytes.count)
        while try t.next() {
            guard t.field == 3, t.wire == 2 else { try t.skip(); continue }
            var l = try t.sub()
            var name = "", keys: [String] = [], values: [String] = [], features: [Buf] = []
            var extent = 4096.0
            while try l.next() {
                switch l.field {
                case 1: name = try l.text()
                case 2: features.append(try l.sub())
                case 3: keys.append(try l.text())
                case 4:
                    var v = try l.sub()
                    var s = "" // so interessam os textos
                    while try v.next() { if v.field == 1 { s = try v.text() } else { try v.skip() } }
                    values.append(s)
                case 5: extent = max(1, Double(try l.varint()))
                default: try l.skip()
                }
            }
            guard name == layer, let k = keys.firstIndex(of: key) else { continue }
            for feature in features {
                var f = feature
                var kind = "", type: UInt64 = 0, geometry: Buf?
                while try f.next() {
                    switch f.field {
                    case 2:
                        var g = try f.sub()
                        while g.p < g.end {
                            let a = try g.varint(), v = try g.varint()
                            if a == UInt64(k), v < UInt64(values.count) { kind = values[Int(v)] }
                        }
                    case 3: type = try f.varint()
                    case 4: geometry = try f.sub()
                    default: try f.skip()
                    }
                }
                guard type == 2, var g = geometry else { continue }
                var x: Int64 = 0, y: Int64 = 0
                var points: [(x: Double, y: Double)] = []
                while g.p < g.end {
                    let c = try g.varint()
                    let cmd = c & 7
                    guard cmd == 1 || cmd == 2 else { continue }
                    var n = c >> 3
                    while n > 0 {
                        n -= 1
                        if cmd == 1 {
                            if points.count > 1 { out.append((kind: kind, points: points)) }
                            points = []
                        }
                        x &+= zigzag(try g.varint())
                        y &+= zigzag(try g.varint())
                        points.append((x: Double(x) / extent, y: Double(y) / extent))
                    }
                }
                if points.count > 1 { out.append((kind: kind, points: points)) }
            }
        }
        return out
    }

    private static func zigzag(_ v: UInt64) -> Int64 {
        Int64(bitPattern: v >> 1) ^ -Int64(bitPattern: v & 1)
    }
}

/// Ruas a volta da rota, para a placa desenhar.
struct Streets {
    static let maxPoints = 600 // igual a STREET_MAX_PTS em route_nav.h (MotoGPS)
    static let zoom = 14       // o mais detalhado que o servidor tem: cerca de 2 km de lado
    private static let radius = 600.0

    struct Way {
        var id: Int
        var coords: [CLLocationCoordinate2D]
        var width: Int
    }

    struct Tile: Hashable {
        var x: Int
        var y: Int
    }

    private var ways: [Int: Way] = [:]

    /// Largura no ecra da placa. 0 = nao se desenha.
    static func width(_ kind: String) -> Int {
        switch kind {
        case "motorway", "trunk": return 13
        case "primary", "secondary": return 11
        case "tertiary": return 9
        case "unclassified", "residential", "living_street": return 7
        default: return 0
        }
    }

    private static func world(_ c: CLLocationCoordinate2D) -> (x: Double, y: Double) {
        let r = max(-85.0, min(85.0, c.latitude)) * Double.pi / 180
        return (x: (c.longitude + 180) / 360, y: (1 - log(tan(r) + 1 / cos(r)) / Double.pi) / 2)
    }

    /// Quadrados de mapa precisos para um troco da rota.
    static func tiles(_ route: RouteModel, from s0: Double, to s1: Double) -> [Tile] {
        var out: [Tile] = []
        var seen = Set<Tile>()
        let n = Double(1 << zoom)
        var s = s0
        while true {
            let c = route.coordinate(at: s)
            let w = world(c)
            let x = w.x * n, y = w.y * n
            let m = 400 / (40_075_017 * cos(c.latitude * Double.pi / 180) / n) // 400 m para cada lado
            for i in Int(y - m)...Int(y + m) {
                for j in Int(x - m)...Int(x + m) {
                    let t = Tile(x: j, y: i)
                    if seen.insert(t).inserted { out.append(t) }
                }
            }
            if s >= s1 { return out }
            s = min(s1, s + 150)
        }
    }

    static func parse(_ data: Data, _ t: Tile) throws -> [Way] {
        let n = Double(1 << zoom)
        var out: [Way] = []
        for l in try VectorTile.lines(data, layer: "streets", key: "kind") {
            let w = width(l.kind)
            guard w > 0 else { continue }
            let coords = l.points.map { p -> CLLocationCoordinate2D in
                let wx = (Double(t.x) + p.x) / n, wy = (Double(t.y) + p.y) / n
                return CLLocationCoordinate2D(latitude: atan(sinh(Double.pi * (1 - 2 * wy))) * 180 / Double.pi,
                                              longitude: wx * 360 - 180)
            }
            out.append(Way(id: (t.x << 40) | (t.y << 20) | out.count, coords: coords, width: w))
        }
        return out
    }

    /// Descarrega os quadrados um a um. Responde na thread principal.
    static func load(_ tiles: [Tile], got: [Way] = [], done: @escaping ([Way]?, String?) -> Void) {
        guard let t = tiles.first else { return DispatchQueue.main.async { done(got, nil) } }
        let url = URL(string: "https://vector.openstreetmap.org/shortbread_v1/\(zoom)/\(t.x)/\(t.y).mvt")!
        MapServer.load(URLRequest(url: url)) { data, error in
            guard let data else { return DispatchQueue.main.async { done(nil, error) } }
            guard let more = try? parse(data, t) else {
                return DispatchQueue.main.async { done(nil, "mapa de ruas estragado") }
            }
            load(Array(tiles.dropFirst()), got: got + more, done: done)
        }
    }

    /// Junta ruas novas e esquece as que ja ficaram longe.
    mutating func add(_ new: [Way], near c: CLLocationCoordinate2D) {
        ways = ways.filter { _, w in
            let v = Geo.local(w.coords[0], origin: c)
            return hypot(v.x, v.y) < 8_000
        }
        for w in new { ways[w.id] = w }
    }

    struct Point {
        var x: Double
        var y: Double
        var width: Int // 0 = comeca uma linha nova
    }

    /// Primeiro as ruas mais proximas e maiores.
    func near(_ center: CLLocationCoordinate2D, origin: CLLocationCoordinate2D) -> [Point] {
        let c = Geo.local(center, origin: origin)
        var pieces: [(rank: Double, width: Int, points: [(x: Double, y: Double)])] = []
        for w in ways.values {
            let pts = w.coords.map { Geo.local($0, origin: origin) }
            var current: [(x: Double, y: Double)] = []
            var rank = Double.infinity
            func close() {
                if current.count > 1 { pieces.append((rank: rank, width: w.width, points: current)) }
                current = []
                rank = .infinity
            }
            for i in 1..<pts.count {
                let d = Self.distance(pts[i - 1], pts[i], c)
                if d > Self.radius { close(); continue }
                if current.isEmpty { current.append(pts[i - 1]) }
                current.append(pts[i])
                rank = min(rank, d - Double(w.width - 7) * 40)
            }
            close()
        }
        pieces.sort { $0.rank < $1.rank }
        var out: [Point] = []
        for p in pieces {
            let line = RouteModel.simplify(p.points, 3)
            if out.count + line.count > Self.maxPoints { break }
            for (i, q) in line.enumerated() { out.append(Point(x: q.x, y: q.y, width: i == 0 ? 0 : p.width)) }
        }
        return out
    }

    private static func distance(_ a: (x: Double, y: Double), _ b: (x: Double, y: Double), _ p: (x: Double, y: Double)) -> Double {
        let dx = b.x - a.x, dy = b.y - a.y
        let l2 = dx * dx + dy * dy
        let t = l2 > 0 ? max(0, min(1, ((p.x - a.x) * dx + (p.y - a.y) * dy) / l2)) : 0
        return hypot(a.x + t * dx - p.x, a.y + t * dy - p.y)
    }
}

/// Limites de velocidade marcados no OpenStreetMap, para um troco da rota (Valhalla).
enum SpeedLimits {
    struct Span {
        var from: Double // m na rota
        var to: Double
        var kmh: Int
    }

    private struct Answer: Decodable {
        struct Edge: Decodable {
            var kmh = 0
            var begin = 0
            var end = 0

            enum CodingKeys: String, CodingKey {
                case speedLimit = "speed_limit", begin = "begin_shape_index", end = "end_shape_index"
            }

            init(from d: Decoder) throws {
                let c = try d.container(keyedBy: CodingKeys.self)
                // falta quando nao se sabe; "unlimited" (texto) quando nao ha limite
                kmh = Int((try? c.decode(Double.self, forKey: .speedLimit)) ?? 0)
                begin = (try? c.decode(Int.self, forKey: .begin)) ?? -1
                end = (try? c.decode(Int.self, forKey: .end)) ?? -1
            }
        }
        var shape: String
        var edges: [Edge]
    }

    /// Responde na thread principal com os limites e ate onde foram pedidos.
    static func load(_ route: RouteModel, from s: Double, done: @escaping ([Span]?, Double) -> Void) {
        var i0 = 0
        while i0 + 2 < route.cum.count, route.cum[i0 + 1] <= s { i0 += 1 }
        var i1 = i0 + 1
        while i1 + 1 < route.cum.count, route.cum[i1] < s + 30_000 { i1 += 1 }
        let start = route.cum[i0], end = route.cum[i1]
        let body: [String: Any] = [
            "encoded_polyline": encode(Array(route.coords[i0...i1])),
            "shape_match": "walk_or_snap",
            "costing": "auto",
            "units": "kilometers",
            "filters": ["attributes": ["edge.speed_limit", "edge.begin_shape_index", "edge.end_shape_index", "shape"],
                        "action": "include"]
        ]
        var rq = URLRequest(url: URL(string: "https://valhalla1.openstreetmap.de/trace_attributes")!)
        rq.httpMethod = "POST"
        rq.setValue("application/json", forHTTPHeaderField: "Content-Type")
        rq.httpBody = try? JSONSerialization.data(withJSONObject: body)
        MapServer.load(rq) { data, _ in
            var out: [Span]?
            if let data, let a = try? JSONDecoder().decode(Answer.self, from: data) { out = spans(route, start, a) }
            DispatchQueue.main.async { done(out, end) }
        }
    }

    private static func spans(_ route: RouteModel, _ start: Double, _ a: Answer) -> [Span] {
        let line = decode(a.shape)
        guard line.count > 1 else { return [] }
        var cum = [0.0]
        for i in 1..<line.count {
            let v = Geo.local(line[i], origin: line[i - 1])
            cum.append(cum[i - 1] + hypot(v.x, v.y))
        }
        // onde fica na rota um ponto da linha devolvida, que pode nao ser exatamente igual
        func place(_ i: Int) -> Double? {
            guard line.indices.contains(i) else { return nil }
            let s = start + cum[i], slack = 60 + cum[i] * 0.02
            guard let m = route.match(line[i], from: s - slack, to: s + slack), m.distance <= 25 else { return nil }
            return m.s
        }
        var out: [Span] = []
        for e in a.edges where e.kmh > 0 && e.kmh <= 200 {
            if let f = place(e.begin), let t = place(e.end), t > f { out.append(Span(from: f, to: t, kmh: e.kmh)) }
        }
        return out
    }

    // Linhas codificadas com 6 casas decimais

    static func encode(_ c: [CLLocationCoordinate2D]) -> String {
        var bytes: [UInt8] = []
        func put(_ v: Int) {
            var u = v < 0 ? ~(v << 1) : v << 1
            while u >= 0x20 {
                bytes.append(UInt8((0x20 | (u & 0x1F)) + 63))
                u >>= 5
            }
            bytes.append(UInt8(u + 63))
        }
        var la = 0, lo = 0
        for p in c {
            let x = Int((p.latitude * 1e6).rounded()), y = Int((p.longitude * 1e6).rounded())
            put(x - la)
            put(y - lo)
            la = x
            lo = y
        }
        return String(decoding: bytes, as: UTF8.self)
    }

    static func decode(_ s: String) -> [CLLocationCoordinate2D] {
        let b = Array(s.utf8)
        var out: [CLLocationCoordinate2D] = []
        var i = 0, la = 0, lo = 0
        func get() -> Int? {
            var r = 0, shift = 0
            while i < b.count, shift < 60 {
                let c = Int(b[i]) - 63
                i += 1
                r |= (c & 0x1F) << shift
                shift += 5
                if c < 0x20 { return r & 1 != 0 ? ~(r >> 1) : r >> 1 }
            }
            return nil
        }
        while let x = get(), let y = get() {
            la += x
            lo += y
            out.append(CLLocationCoordinate2D(latitude: Double(la) / 1e6, longitude: Double(lo) / 1e6))
        }
        return out
    }
}
