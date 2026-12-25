import Foundation

// Protocolo com a placa. Tem de ser igual a route_nav.cpp, cover.cpp e ancs_nav.cpp (MotoGPS).

enum ManeuverKind: UInt8 {
    case straight = 0, turn = 1, roundabout = 2, uturn = 3, arrive = 4, start = 5
}

struct NavState {
    var active = false
    var rerouting = false
    var arrived = false
    var onRoute = false
    var noGPS = false
    var kind: ManeuverKind = .straight
    var exitNumber = 0
    var angle = 0.0            // graus, negativo = esquerda
    var distance = 0.0         // m, ate a manobra
    var remaining = 0.0        // m
    var remainingTime = 0.0    // s
    var progress = 0.0         // 0...1
    var speedKmh = 0.0
    var eta: Date?
    var heading = 0.0
    var routeId: UInt8 = 0
    var x = 0.0, y = 0.0       // m, no referencial da rota enviada
    var limit = 0              // km/h, 0 = desconhecido
    var frame: UInt8 = 0       // muda quando muda a origem das coordenadas

    static let limitMargin = 3.0 // igual a LIMIT_MARGIN em ui_map.cpp (MotoGPS)
    var speeding: Bool { limit > 0 && speedKmh > Double(limit) + Self.limitMargin }
}

enum Packets {
    private static func int<T: BinaryFloatingPoint>(_ v: T, _ lo: Int, _ hi: Int) -> Int {
        guard v.isFinite else { return 0 }
        return max(lo, min(hi, Int(v.rounded())))
    }
    private static func add16(_ d: inout Data, _ v: Int) {
        let u = UInt16(truncatingIfNeeded: v)
        d.append(UInt8(u & 0xFF))
        d.append(UInt8(u >> 8))
    }
    private static func add32(_ d: inout Data, _ v: Int) {
        add16(&d, v & 0xFFFF)
        add16(&d, (v >> 16) & 0xFFFF)
    }

    static func state(_ s: NavState) -> Data {
        var flags = 0
        if s.active { flags |= 1 }
        if s.rerouting { flags |= 2 }
        if s.arrived { flags |= 4 }
        if s.onRoute { flags |= 8 }
        if s.noGPS { flags |= 16 }
        var d = Data([1, UInt8(flags), s.kind.rawValue, UInt8(max(0, min(20, s.exitNumber)))])
        add16(&d, int(s.angle, -180, 180))
        add32(&d, int(s.distance, 0, 9_999_999))
        add32(&d, 0) // reservado
        add32(&d, int(s.remaining, 0, 9_999_999))
        add32(&d, int(s.remainingTime, 0, 999_999))
        add16(&d, int(s.progress * 1000, 0, 1000))
        add16(&d, int(s.speedKmh * 10, 0, 4000))
        if let eta = s.eta {
            let c = Calendar.current.dateComponents([.hour, .minute], from: eta)
            add16(&d, (c.hour ?? 0) * 60 + (c.minute ?? 0))
        } else {
            add16(&d, 0xFFFF)
        }
        add16(&d, int(s.heading * 10, 0, 3600))
        d.append(s.routeId)
        add16(&d, int(s.x, -32000, 32000))
        add16(&d, int(s.y, -32000, 32000))
        d.append(UInt8(max(0, min(255, s.limit))))
        d.append(s.frame)
        return d
    }

    /// Apresenta a app do iPhone a placa, que passa a pedir-lhe capas e fotos.
    static let hello = Data([10, 1])

    /// Que favoritos tem morada definida, para o menu da placa.
    static func favorites(home: Bool, work: Bool) -> Data { Data([11, (home ? 1 : 0) | (work ? 2 : 0)]) }

    /// Aviso curto que aparece durante alguns segundos na placa.
    static func notice(_ text: String) -> Data {
        var t = text
        while t.utf8.count > 90 { t.removeLast() }
        return Data([12]) + Data(t.utf8)
    }

    /// Ruas a volta. Uma lista vazia apaga as que la estao.
    static func streets(frame: UInt8, id: UInt8, points: [Streets.Point], max size: Int) -> [Data] {
        let per = max(1, (size - 5) / 5)
        let parts = max(1, (points.count + per - 1) / per)
        return (0..<parts).map { p in
            var d = Data([6, frame, id, UInt8(p), UInt8(parts)])
            for q in points[(p * per)..<min(points.count, (p + 1) * per)] {
                add16(&d, int(q.x, -32000, 32000))
                add16(&d, int(q.y, -32000, 32000))
                d.append(UInt8(q.width))
            }
            return d
        }
    }

    /// Imagem comprimida: 8 = capa do album, 9 = foto do contacto. nil = sem imagem.
    /// Uma imagem que nao caiba em 255 partes (pacotes muito pequenos) tambem conta como sem imagem.
    static func image(type: UInt8, id: UInt8, data: [UInt8]?, max size: Int) -> [Data] {
        let per = max(1, size - 4)
        guard let data, !data.isEmpty, data.count <= per * 255 else { return [Data([type, id, 0, 0])] }
        let parts = (data.count + per - 1) / per
        return (0..<parts).map { p in
            Data([type, id, UInt8(p), UInt8(parts)]) + Data(data[(p * per)..<min(data.count, (p + 1) * per)])
        }
    }

    static func street(_ text: String) -> Data {
        var t = text
        while t.utf8.count > 120 { t.removeLast() }
        return Data([2]) + Data(t.utf8)
    }

    static func route(id: UInt8, points: [(x: Double, y: Double)]) -> [Data] {
        let per = 40
        let parts = max(1, (points.count + per - 1) / per)
        return (0..<parts).map { p in
            var d = Data([3, id, UInt8(p), UInt8(parts)])
            for q in points[(p * per)..<min(points.count, (p + 1) * per)] {
                add16(&d, int(q.x, -32000, 32000))
                add16(&d, int(q.y, -32000, 32000))
            }
            return d
        }
    }
}
