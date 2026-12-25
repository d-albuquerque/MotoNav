import Foundation

/// Um sitio partilhado pelo Google Maps: abre a ligacao curta ate encontrar as coordenadas.
/// A mesma logica esta em SharedLink.java (MotoNavAndroid).
final class SharedLink: NSObject, URLSessionTaskDelegate {
    enum Found {
        case place(SavedPlace)
        case search(String) // a partilha so traz o nome
        case failed(String)
    }

    private static let num = #"(-?\d{1,3}(?:\.\d+)?)"#
    private static let pair = #"^\s*(?:loc:)?"# + num + #"\s*,[\s+]*"# + num + #"\s*$"#
    private static let pin = "!3d" + num + "!4d" + num
    private static let stop = "!1d" + num + "!2d" + num // longitude primeiro
    private static let view = "/maps/@" + num + "," + num
    private static let marker = #"markers=[^&"\\]*?"# + num + "(?:%2C|,)" + num
    private static let google = #"^(.+\.)?(goo\.gl|share\.google|google\.(com|[a-z]{2}|com?\.[a-z]{2}))$"#

    private var name = ""
    private var query = ""
    private var coordinate: (lat: Double, lon: Double)?
    private let label: String
    private let done: (Found) -> Void
    private lazy var session = URLSession(configuration: .ephemeral, delegate: self, delegateQueue: .main)

    private init(label: String, done: @escaping (Found) -> Void) {
        self.label = label
        self.done = done
    }

    /// Chamar na thread principal; responde na mesma.
    static func resolve(_ text: String, done: @escaping (Found) -> Void) {
        let link = text.range(of: #"https?://\S+"#, options: .regularExpression)
        let label = String(link.map { text[..<$0.lowerBound] } ?? text[...]).trimmingCharacters(in: .whitespacesAndNewlines)
        let l = SharedLink(label: label, done: done)
        if let link {
            l.open(String(text[link]), hops: 7)
        } else {
            _ = l.point(label)
            l.finish()
        }
    }

    private func finish(_ error: String? = nil) {
        session.finishTasksAndInvalidate() // a sessao segura este objeto ate aqui
        if let error { return done(.failed(error)) }
        let first = label.components(separatedBy: "\n")[0].trimmingCharacters(in: .whitespaces)
        if let c = coordinate {
            let n = !name.isEmpty ? name : !first.isEmpty ? first : "Ponto no mapa"
            return done(.place(SavedPlace(name: n, latitude: c.lat, longitude: c.lon)))
        }
        let q = !query.isEmpty ? query : label.replacingOccurrences(of: #"\s*\n\s*"#, with: ", ", options: .regularExpression)
        done(q.count < 3 ? .failed("Não consegui perceber que sítio é este.") : .search(q))
    }

    private func open(_ address: String, hops: Int) {
        let safe = address.replacingOccurrences(of: "^http:", with: "https:", options: .regularExpression)
        guard hops > 0, let url = URL(string: safe), let host = url.host?.lowercased(),
              !Self.groups(Self.google, host).isEmpty else { return finish() }
        if host.hasPrefix("consent.") { // pagina de cookies: o destino vem no endereco
            guard let next = param(url, "continue") else { return finish() }
            return open(next, hops: hops - 1)
        }
        read(url)
        if coordinate != nil { return finish() }
        var rq = URLRequest(url: url)
        rq.timeoutInterval = 12
        rq.setValue("MotoNav/1.0 (projeto pessoal, visor para mota)", forHTTPHeaderField: "User-Agent")
        rq.setValue("pt-PT", forHTTPHeaderField: "Accept-Language")
        session.dataTask(with: rq) { data, response, error in
            if let error { return self.finish("Não consegui abrir a ligação. " + error.localizedDescription) }
            let http = response as? HTTPURLResponse
            let code = http?.statusCode ?? 0
            if (300..<400).contains(code), let next = http?.value(forHTTPHeaderField: "Location"),
               let to = URL(string: next, relativeTo: url) {
                return self.open(to.absoluteString, hops: hops - 1)
            }
            if code == 200, let data { self.page(String(decoding: data, as: UTF8.self)) }
            self.finish()
        }.resume()
    }

    /// Os saltos sao seguidos um a um, para ler cada endereco.
    func urlSession(_ s: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        completionHandler(nil)
    }

    /// O que se consegue saber so pelo endereco.
    private func read(_ url: URL) {
        for k in ["destination", "daddr", "query", "q"] {
            guard let v = param(url, k), !v.trimmingCharacters(in: .whitespaces).isEmpty else { continue }
            if !point(v) { text(v) }
            return
        }
        let all = url.absoluteString
        let path = url.path(percentEncoded: true)
        let parts = path.components(separatedBy: "/")
        if path.contains("/maps/dir/") { // um trajeto: interessa o destino
            if let m = Self.groups(Self.stop, all).last { _ = set(m[1], m[0]) }
            let stops = parts.dropFirst(3).prefix { !$0.hasPrefix("@") && !$0.hasPrefix("data=") }
            let last = decode(stops.last ?? "")
            if !point(last) { text(last) }
            return
        }
        if path.contains("/maps/place/") || path.contains("/maps/search/"), parts.count > 3 {
            let v = decode(parts[3])
            if !point(v) { text(v) }
        }
        if let m = Self.groups(Self.pin, all).first ?? Self.groups(Self.view, all).first { _ = set(m[0], m[1]) }
    }

    private func text(_ v: String) {
        let t = v.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !t.isEmpty else { return }
        query = t
        // "38°42'25.1"N 9°08'08.5"W" nao e nome que se apresente
        name = t.contains("°") ? "" : t.components(separatedBy: ",")[0].trimmingCharacters(in: .whitespaces)
    }

    private func point(_ v: String) -> Bool {
        guard let m = Self.groups(Self.pair, v).first else { return false }
        return set(m[0], m[1])
    }

    private func set(_ a: String, _ b: String) -> Bool {
        guard let x = Double(a), let y = Double(b), abs(x) <= 85, abs(y) <= 180, x != 0 || y != 0 else { return false }
        coordinate = (lat: x, lon: y)
        return true
    }

    private func page(_ html: String) {
        if let m = Self.groups(Self.marker, html).first { _ = set(m[0], m[1]); return }
        let pins = Set(Self.groups(Self.pin, html)) // varios sitios na pagina: nao se adivinha qual e
        if pins.count == 1, let m = pins.first { _ = set(m[0], m[1]) }
    }

    private func param(_ url: URL, _ key: String) -> String? {
        for p in (url.query(percentEncoded: true) ?? "").components(separatedBy: "&") where p.hasPrefix(key + "=") {
            return decode(String(p.dropFirst(key.count + 1)))
        }
        return nil
    }

    private func decode(_ s: String) -> String {
        let t = s.replacingOccurrences(of: "+", with: " ")
        return t.removingPercentEncoding ?? t
    }

    /// Os grupos de cada ocorrencia.
    private static func groups(_ pattern: String, _ s: String) -> [[String]] {
        guard let r = try? NSRegularExpression(pattern: pattern, options: .caseInsensitive) else { return [] }
        let ns = s as NSString
        return r.matches(in: s, range: NSRange(location: 0, length: ns.length)).map { m in
            (1..<m.numberOfRanges).map { i in
                let g = m.range(at: i)
                return g.location == NSNotFound ? "" : ns.substring(with: g)
            }
        }
    }
}
