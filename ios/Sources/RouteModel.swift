import CoreLocation
import Foundation
import MapKit

struct Maneuver {
    var s: Double              // m desde o inicio da rota
    var end = 0.0              // onde se sai da rotunda (0 nas outras manobras)
    var kind: ManeuverKind
    var exitNumber = 0
    var angle = 0.0
    var label: String          // o que aparece na placa
}

enum Geo {
    static let metersPerDegree = 111_195.0

    static func bearing(_ a: CLLocationCoordinate2D, _ b: CLLocationCoordinate2D) -> Double {
        let p1 = a.latitude * .pi / 180, p2 = b.latitude * .pi / 180
        let dl = (b.longitude - a.longitude) * .pi / 180
        let y = sin(dl) * cos(p2)
        let x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl)
        let d = atan2(y, x) * 180 / .pi
        return d < 0 ? d + 360 : d
    }

    /// Diferenca entre dois rumos, de -180 a 180 (positivo = direita).
    static func turn(from a: Double, to b: Double) -> Double {
        var d = (b - a).truncatingRemainder(dividingBy: 360)
        if d > 180 { d -= 360 }
        if d < -180 { d += 360 }
        return d
    }

    /// Metros (este, norte) em relacao a uma origem proxima.
    static func local(_ c: CLLocationCoordinate2D, origin o: CLLocationCoordinate2D) -> (x: Double, y: Double) {
        ((c.longitude - o.longitude) * metersPerDegree * cos(o.latitude * .pi / 180),
         (c.latitude - o.latitude) * metersPerDegree)
    }
}

/// Uma rota pronta a seguir: linha, distancias acumuladas e manobras.
struct RouteModel {
    let coords: [CLLocationCoordinate2D]
    let cum: [Double]
    let travelTime: Double
    private(set) var maneuvers: [Maneuver] = []

    var total: Double { cum.last ?? 0 }

    struct Match {
        var index: Int
        var s: Double
        var distance: Double
        var coordinate: CLLocationCoordinate2D
    }

    init?(_ route: MKRoute) {
        var pts = Self.coordinates(route.polyline)
        // pontos repetidos dariam rumos sem sentido
        pts = pts.enumerated().filter { i, c in
            i == 0 || c.latitude != pts[i - 1].latitude || c.longitude != pts[i - 1].longitude
        }.map { $0.element }
        guard pts.count >= 2 else { return nil }
        coords = pts
        var acc = [0.0]
        for i in 1..<pts.count {
            let v = Geo.local(pts[i], origin: pts[i - 1])
            acc.append(acc[i - 1] + hypot(v.x, v.y))
        }
        cum = acc
        travelTime = route.expectedTravelTime
        maneuvers = buildManeuvers(route.steps)
    }

    private static func coordinates(_ line: MKPolyline) -> [CLLocationCoordinate2D] {
        var c = [CLLocationCoordinate2D](repeating: CLLocationCoordinate2D(), count: line.pointCount)
        line.getCoordinates(&c, range: NSRange(location: 0, length: line.pointCount))
        return c
    }

    func coordinate(at s: Double) -> CLLocationCoordinate2D {
        if s <= 0 { return coords[0] }
        if s >= total { return coords[coords.count - 1] }
        var lo = 0, hi = cum.count - 1
        while hi - lo > 1 {
            let mid = (lo + hi) / 2
            if cum[mid] <= s { lo = mid } else { hi = mid }
        }
        let t = (s - cum[lo]) / max(cum[hi] - cum[lo], 0.001)
        let a = coords[lo], b = coords[hi]
        return CLLocationCoordinate2D(latitude: a.latitude + (b.latitude - a.latitude) * t,
                                      longitude: a.longitude + (b.longitude - a.longitude) * t)
    }

    func bearing(from s0: Double, to s1: Double) -> Double {
        Geo.bearing(coordinate(at: s0), coordinate(at: s1))
    }

    /// A manobra a mostrar em s. Uma rotunda fica ate a mota sair dela.
    func next(at s: Double) -> Maneuver {
        for (i, m) in maneuvers.enumerated() {
            var until = m.s - 2
            if m.end > m.s {
                until = m.end + 8 // margem para o erro do GPS
                if i + 1 < maneuvers.count { until = max(m.end, min(until, maneuvers[i + 1].s - 10)) }
            }
            if s < until { return m }
        }
        return maneuvers[maneuvers.count - 1]
    }

    /// Ponto da rota mais proximo, so entre as distancias indicadas.
    /// Com course >= 0, evita os trocos em sentido contrario: a estrada por onde se entra
    /// numa rotunda e a por onde se sai podem estar a poucos metros uma da outra.
    /// Com expected >= 0, desconfia de saltos para longe dessa distancia.
    func match(_ c: CLLocationCoordinate2D, from s0: Double = 0, to s1: Double = .infinity, course: Double = -1,
               expected: Double = -1) -> Match? {
        var best: Match?
        var bestScore = Double.infinity
        for i in 0..<(coords.count - 1) where cum[i + 1] >= s0 && cum[i] <= s1 {
            let a = Geo.local(coords[i], origin: c), b = Geo.local(coords[i + 1], origin: c)
            let dx = b.x - a.x, dy = b.y - a.y
            let l2 = dx * dx + dy * dy
            let t = l2 > 0 ? max(0, min(1, -(a.x * dx + a.y * dy) / l2)) : 0
            let d = hypot(a.x + t * dx, a.y + t * dy)
            var score = d
            if course >= 0, abs(Geo.turn(from: course, to: atan2(dx, dy) * 180 / .pi)) > 110 { score += 25 }
            if expected >= 0 { score += 0.15 * max(0, abs(cum[i] + t * (cum[i + 1] - cum[i]) - expected) - 15) }
            if score < bestScore {
                bestScore = score
                let s = cum[i] + t * (cum[i + 1] - cum[i])
                best = Match(index: i, s: s, distance: d, coordinate: coordinate(at: s))
            }
        }
        return best
    }

    /// Troco da rota em metros a volta da origem, simplificado para caber na placa.
    func window(from s0: Double, to s1: Double, origin: CLLocationCoordinate2D, maxPoints: Int) -> [(x: Double, y: Double)] {
        let a = max(0, s0), b = min(total, s1)
        var pts = [Geo.local(coordinate(at: a), origin: origin)]
        for i in coords.indices where cum[i] > a && cum[i] < b {
            pts.append(Geo.local(coords[i], origin: origin))
        }
        pts.append(Geo.local(coordinate(at: b), origin: origin))
        var tolerance = 1.0
        var out = Self.simplify(pts, tolerance)
        while out.count > maxPoints {
            tolerance *= 1.6
            out = Self.simplify(pts, tolerance)
        }
        return out
    }

    /// Douglas-Peucker sem recursao.
    static func simplify(_ p: [(x: Double, y: Double)], _ tolerance: Double) -> [(x: Double, y: Double)] {
        guard p.count > 2 else { return p }
        var keep = [Bool](repeating: false, count: p.count)
        keep[0] = true
        keep[p.count - 1] = true
        var stack = [(0, p.count - 1)]
        while let (i, j) = stack.popLast() {
            guard j - i > 1 else { continue }
            let dx = p[j].x - p[i].x, dy = p[j].y - p[i].y
            let l2 = dx * dx + dy * dy
            var worst = 0.0, k = i
            for m in (i + 1)..<j {
                let ex = p[m].x - p[i].x, ey = p[m].y - p[i].y
                let t = l2 > 0 ? max(0, min(1, (ex * dx + ey * dy) / l2)) : 0
                let d = hypot(ex - t * dx, ey - t * dy)
                if d > worst { worst = d; k = m }
            }
            if worst > tolerance {
                keep[k] = true
                stack.append((i, k))
                stack.append((k, j))
            }
        }
        return p.indices.filter { keep[$0] }.map { p[$0] }
    }

    // MARK: Manobras

    private func angle(at s: Double, end: Double? = nil) -> Double {
        // junto a rotunda a estrada ja desvia: mede-se o rumo de entrada mais atras
        let before = end == nil ? bearing(from: s - 28, to: s - 4) : bearing(from: s - 50, to: s - 20)
        let after = end.map { bearing(from: $0 + 12, to: $0 + 32) } ?? bearing(from: s + 4, to: s + 28)
        return Geo.turn(from: before, to: after)
    }

    /// A Apple nao diz onde se sai da rotunda. Dentro dela a linha curva sempre para
    /// a esquerda; a saida e onde volta a curvar para a direita ou segue a direito.
    private func roundaboutEnd(from s: Double) -> Double {
        let step = 4.0
        var end = s + 25, left = 0.0, right = 0.0
        var p = s, h = bearing(from: s - step, to: s + step)
        while p < min(s + 400, total - 2 * step) {
            p += step
            let b = bearing(from: p - step, to: p + step)
            let t = Geo.turn(from: h, to: b)
            h = b
            if t < -1.5 {
                left -= t
                right = 0
                end = p
            } else {
                right += max(0, t)
                if left >= 15 {
                    if right > 12 || p - end > 16 { break }
                } else if right > 12 { // ainda e a curva de entrada
                    left = 0
                    if p > s + 60 { break }
                }
            }
        }
        return min(left >= 15 ? end : s + 25, total)
    }

    /// -1 esquerda, 1 direita, 0 nenhuma
    private static func side(_ text: String) -> Double {
        let t = text.lowercased()
        let l = t.range(of: "esquerda") ?? t.range(of: "left")
        let r = t.range(of: "direita") ?? t.range(of: "right")
        switch (l, r) {
        case let (l?, r?): return l.lowerBound < r.lowerBound ? -1 : 1
        case (_?, nil): return -1
        case (nil, _?): return 1
        default: return 0
        }
    }

    private func buildManeuvers(_ steps: [MKRoute.Step]) -> [Maneuver] {
        // onde comeca cada passo, ao longo da rota
        var starts: [Double] = []
        var last = 0.0
        for step in steps {
            if let c = Self.coordinates(step.polyline).first,
               let m = match(c, from: last - 1, to: last + step.distance + 5_000) ?? match(c), m.distance < 60 {
                last = max(last, m.s)
            }
            starts.append(last)
        }
        // A Apple nao documenta se a instrucao se refere ao inicio ou ao fim do
        // passo. Compara-se "direita/esquerda" do texto com a curva real.
        var voteStart = 0.0, voteEnd = 0.0
        for i in steps.indices {
            let want = Self.side(steps[i].instructions)
            guard want != 0, !Self.isRoundabout(steps[i].instructions) else { continue }
            let end = i + 1 < starts.count ? starts[i + 1] : total
            if starts[i] > 30 { voteStart += want * max(-90, min(90, angle(at: starts[i]))) }
            if end < total - 30 { voteEnd += want * max(-90, min(90, angle(at: end))) }
        }
        let atEnd = voteEnd > voteStart

        var out: [Maneuver] = []
        for i in steps.indices {
            let text = steps[i].instructions.trimmingCharacters(in: .whitespacesAndNewlines)
            let s = atEnd ? (i + 1 < starts.count ? starts[i + 1] : total) : starts[i]
            guard !text.isEmpty, s > 15, s < total - 15 else { continue }
            let low = text.lowercased()
            var m = Maneuver(s: s, kind: .turn, label: Self.shortLabel(text))
            if Self.isRoundabout(text) {
                m.kind = .roundabout
                m.end = roundaboutEnd(from: s)
                m.angle = angle(at: s, end: m.end)
                m.exitNumber = Self.exitNumber(low)
                if m.exitNumber > 0 { m.label = "\(m.exitNumber).ª saída · " + m.label }
            } else if low.contains("inversão de marcha") || low.contains("inverta") || low.contains("meia-volta") || low.contains("u-turn") {
                m.kind = .uturn
                m.angle = -180
            } else {
                m.angle = angle(at: s)
                let want = Self.side(text)
                // o texto manda no lado; a geometria manda no angulo
                if want != 0, m.angle * want < 15 { m.angle = want * max(30, abs(m.angle)) }
                if want == 0, abs(m.angle) < 20 { m.kind = .straight }
            }
            out.append(m)
        }
        out.append(Maneuver(s: total, kind: .arrive, label: "Destino"))
        return out
    }

    private static func isRoundabout(_ t: String) -> Bool {
        let l = t.lowercased()
        return l.contains("rotunda") || l.contains("rotatória") || l.contains("roundabout")
    }

    static func exitNumber(_ low: String) -> Int {
        if let r = low.range(of: #"\d+(?=\s*\.?\s*(ª|a|st|nd|rd|th)?\s*(saída|exit))"#, options: .regularExpression) {
            return Int(low[r]) ?? 0
        }
        let words = [["primeira", "first"], ["segunda", "second"], ["terceira", "third"], ["quarta", "fourth"], ["quinta", "fifth"]]
        for (i, w) in words.enumerated() where w.contains(where: { low.contains($0 + " saída") || low.contains($0 + " exit") }) {
            return i + 1
        }
        return 0
    }

    /// "Vire à direita para a Rua Augusta" -> "Rua Augusta"
    static func shortLabel(_ text: String) -> String {
        for sep in [" para a ", " para o ", " para ", " em direção a ", " onto ", " toward ", " na ", " no "] {
            if let r = text.range(of: sep, options: .caseInsensitive) {
                let rest = text[r.upperBound...].trimmingCharacters(in: CharacterSet(charactersIn: " .,"))
                if rest.count >= 3, side(rest) == 0 { return rest }
            }
        }
        return text
    }
}
