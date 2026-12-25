import Contacts
import UIKit

/// Imagens pedidas pela placa: capa do album e foto de quem liga ou escreve.
/// O iOS nao deixa ler a capa do Spotify nem as fotos das notificacoes, por isso
/// a capa vem do catalogo do iTunes e a foto vem dos contactos, pelo nome.
final class Pictures {
    static let coverSize = 360, photoSize = 92 // iguais a COVER_BG e PHOTO_SIZE em cover.h (MotoGPS)

    private let board: BoardLink
    private let contacts = CNContactStore()
    private let work = DispatchQueue(label: "pictures")
    private var lastCover: (key: String, data: [UInt8])?

    init(board: BoardLink) {
        self.board = board
        board.onRequest = { [weak self] d in self?.handle(d) }
        contacts.requestAccess(for: .contacts) { _, _ in }
    }

    /// [3 = capa | 4 = foto, numero, texto\0 texto]
    private func handle(_ d: Data) {
        let b = [UInt8](d)
        guard b.count > 2 else { return }
        let parts = b[2...].split(separator: 0, maxSplits: 1, omittingEmptySubsequences: false)
            .map { String(decoding: $0, as: UTF8.self) }
        let first = parts[0], second = parts.count > 1 ? parts[1] : ""
        let type: UInt8 = b[0] == 3 ? 8 : 9, id = b[1]
        // com o ecra desligado, o iOS so da alguns segundos: pede tempo para acabar
        let app = UIApplication.shared
        var task = UIBackgroundTaskIdentifier.invalid
        let finish = {
            if task != .invalid { app.endBackgroundTask(task); task = .invalid }
        }
        task = app.beginBackgroundTask(expirationHandler: finish)
        let reply: ([UInt8]?) -> Void = { [weak self] data in
            DispatchQueue.main.async {
                defer { finish() }
                // a placa pode ter-se desligado enquanto a imagem era preparada
                guard let self, self.board.status == .ready else { return }
                Packets.image(type: type, id: id, data: data, max: self.board.maxPacket).forEach(self.board.send)
            }
        }
        switch b[0] {
        case 3: cover(artist: first, title: second, done: reply)
        case 4: work.async { reply(self.photo(title: first, subtitle: second)) }
        default: finish()
        }
    }

    // MARK: Capa

    private struct Found: Decodable {
        struct Song: Decodable { var artworkUrl100: String? }
        var results: [Song]
    }

    private func cover(artist: String, title: String, done: @escaping ([UInt8]?) -> Void) {
        let key = artist + "|" + title
        if let c = lastCover, c.key == key { return done(c.data) }
        var u = URLComponents(string: "https://itunes.apple.com/search")!
        u.queryItems = [URLQueryItem(name: "entity", value: "song"), URLQueryItem(name: "limit", value: "1"),
                        URLQueryItem(name: "country", value: "PT"), URLQueryItem(name: "term", value: artist + " " + title)]
        URLSession.shared.dataTask(with: u.url!) { data, _, _ in
            guard let data, let f = try? JSONDecoder().decode(Found.self, from: data),
                  let s = f.results.first?.artworkUrl100?.replacingOccurrences(of: "100x100bb", with: "600x600bb"),
                  let url = URL(string: s) else { return done(nil) }
            URLSession.shared.dataTask(with: url) { [weak self] data, _, _ in
                guard let data, let image = UIImage(data: data), let c = Self.jpeg(image) else { return done(nil) }
                DispatchQueue.main.async { self?.lastCover = (key: key, data: c) }
                done(c)
            }.resume()
        }.resume()
    }

    // MARK: Foto do contacto

    private func photo(title: String, subtitle: String) -> [UInt8]? {
        // em grupos o nome de quem escreve pode vir no subtitulo ou antes de " @ "
        let names = [subtitle, title, title.components(separatedBy: " @ ")[0]]
            .map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
            .filter { !$0.isEmpty }
        for n in names {
            if let found = picture(of: n), let c = Self.compress(found, size: Self.photoSize) { return c }
        }
        return nil
    }

    private func picture(of name: String) -> UIImage? {
        let keys: [CNKeyDescriptor] = [CNContactFormatter.descriptorForRequiredKeys(for: .fullName),
                                       CNContactNicknameKey as CNKeyDescriptor,
                                       CNContactThumbnailImageDataKey as CNKeyDescriptor]
        let digits = name.filter { $0.isNumber }
        let isNumber = digits.count >= 6 && !name.contains { $0.isLetter }
        let predicate = isNumber ? CNContact.predicateForContacts(matching: CNPhoneNumber(stringValue: name))
                                 : CNContact.predicateForContacts(matchingName: name)
        guard let found = try? contacts.unifiedContacts(matching: predicate, keysToFetch: keys) else { return nil }
        let options: String.CompareOptions = [.caseInsensitive, .diacriticInsensitive]
        let exact = found.first { c in
            let full = CNContactFormatter.string(from: c, style: .fullName) ?? ""
            return full.compare(name, options: options) == .orderedSame || c.nickname.compare(name, options: options) == .orderedSame
        }
        // sem nome igual, so serve se nao houver duvida
        guard let c = exact ?? (found.count == 1 ? found[0] : nil), let d = c.thumbnailImageData else { return nil }
        return UIImage(data: d)
    }

    // MARK: Compressao

    /// Quadrado central, no tamanho pedido.
    private static func square(_ image: UIImage, size: Int) -> UIImage {
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.opaque = true
        format.preferredRange = .standard
        let side = CGFloat(size)
        let k = side / max(1, min(image.size.width, image.size.height))
        let w = image.size.width * k, h = image.size.height * k
        return UIGraphicsImageRenderer(size: CGSize(width: side, height: side), format: format).image { c in
            c.cgContext.interpolationQuality = .high
            image.draw(in: CGRect(x: (side - w) / 2, y: (side - h) / 2, width: w, height: h))
        }
    }

    /// Capa em JPEG, com a melhor qualidade que caiba em 26 KB, para nao demorar demasiado por Bluetooth.
    private static func jpeg(_ image: UIImage) -> [UInt8]? {
        let small = square(image, size: coverSize)
        var out: Data?
        for q in stride(from: 0.85, through: 0.25, by: -0.1) {
            out = small.jpegData(compressionQuality: q)
            if let out, out.count <= 26_000 { break }
        }
        return out.map { [UInt8]($0) }
    }

    /// Imagem comprimida em blocos BC1: 4x4 pontos em 8 bytes.
    static func compress(_ image: UIImage, size: Int) -> [UInt8]? {
        let small = square(image, size: size)
        guard let cg = small.cgImage else { return nil }
        var px = [UInt8](repeating: 0, count: size * size * 4)
        let ok = px.withUnsafeMutableBytes { raw -> Bool in
            guard let c = CGContext(data: raw.baseAddress, width: size, height: size, bitsPerComponent: 8, bytesPerRow: size * 4,
                                    space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue) else { return false }
            c.draw(cg, in: CGRect(x: 0, y: 0, width: size, height: size))
            return true
        }
        return ok ? encode(px, size: size) : nil
    }

    private static func pack(_ c: [Int]) -> Int {
        (((c[0] * 31 + 127) / 255) << 11) | (((c[1] * 63 + 127) / 255) << 5) | ((c[2] * 31 + 127) / 255)
    }

    private static func unpack(_ v: Int) -> [Int] {
        [(v >> 11) * 255 / 31, ((v >> 5) & 63) * 255 / 63, (v & 31) * 255 / 31]
    }

    static func encode(_ rgba: [UInt8], size: Int) -> [UInt8] {
        var out: [UInt8] = []
        out.reserveCapacity(size * size / 2)
        let weights = [3, 0, 2, 1]
        for by in stride(from: 0, to: size, by: 4) {
            for bx in stride(from: 0, to: size, by: 4) {
                var p: [[Int]] = []
                for i in 0..<16 {
                    let o = ((by + i / 4) * size + bx + i % 4) * 4
                    p.append([Int(rgba[o]), Int(rgba[o + 1]), Int(rgba[o + 2])])
                }
                let axis = mainAxis(p)
                var lo = 0, hi = 0 // os pontos extremos na direcao em que a cor mais varia
                var least = Double.infinity, most = -Double.infinity
                for i in 0..<16 {
                    let d = Double(p[i][0]) * axis[0] + Double(p[i][1]) * axis[1] + Double(p[i][2]) * axis[2]
                    if d < least { least = d; lo = i }
                    if d > most { most = d; hi = i }
                }
                let c0 = pack(p[hi]), c1 = pack(p[lo])
                let a = unpack(c0), b = unpack(c1)
                var palette: [[Int]] = []
                for w in weights { palette.append((0..<3).map { (a[$0] * w + b[$0] * (3 - w)) / 3 }) }
                out += [UInt8(c0 & 255), UInt8(c0 >> 8), UInt8(c1 & 255), UInt8(c1 >> 8)]
                for y in 0..<4 {
                    var row = 0
                    for x in 0..<4 {
                        let q = p[y * 4 + x]
                        var best = 0, bestError = Int.max
                        for i in 0..<4 {
                            let r = palette[i][0] - q[0], g = palette[i][1] - q[1], u = palette[i][2] - q[2]
                            let e = r * r + g * g + u * u
                            if e < bestError { bestError = e; best = i }
                        }
                        row |= best << (x * 2)
                    }
                    out.append(UInt8(row))
                }
            }
        }
        return out
    }

    /// Direcao principal das cores do bloco (iteracao de potencias).
    private static func mainAxis(_ p: [[Int]]) -> [Double] {
        var mean = [0.0, 0.0, 0.0]
        for q in p { for k in 0..<3 { mean[k] += Double(q[k]) / 16 } }
        var m = [[Double]](repeating: [0, 0, 0], count: 3)
        for q in p {
            for i in 0..<3 {
                for j in 0..<3 { m[i][j] += (Double(q[i]) - mean[i]) * (Double(q[j]) - mean[j]) }
            }
        }
        var k = 0
        for i in 1..<3 where m[i][i] > m[k][k] { k = i }
        var v = m[k]
        for _ in 0..<6 {
            var r = [0.0, 0.0, 0.0]
            for i in 0..<3 { for j in 0..<3 { r[i] += m[i][j] * v[j] } }
            let len = max(abs(r[0]), abs(r[1]), abs(r[2]))
            if len < 1e-9 { break }
            v = r.map { $0 / len }
        }
        return v
    }
}
