import Combine
import CoreLocation
import Foundation
import MapKit

/// Calcula a rota, segue a posicao e envia tudo a placa.
final class NavEngine: NSObject, ObservableObject, CLLocationManagerDelegate {
    @Published private(set) var preview: MKRoute?
    @Published private(set) var navigating = false
    @Published private(set) var state = NavState()
    @Published private(set) var label = ""
    @Published private(set) var busy = false
    @Published private(set) var locationDenied = false
    @Published var message: String?
    @Published var avoidHighways = UserDefaults.standard.bool(forKey: "avoidHighways") {
        didSet { UserDefaults.standard.set(avoidHighways, forKey: "avoidHighways") }
    }
    @Published var avoidTolls = UserDefaults.standard.bool(forKey: "avoidTolls") {
        didSet { UserDefaults.standard.set(avoidTolls, forKey: "avoidTolls") }
    }

    private(set) var destination: MKMapItem?
    private let board: BoardLink
    private let manager = CLLocationManager()
    private var location: CLLocation?
    private var route: RouteModel?
    private var timer: Timer?

    private var s = 0.0                 // m percorridos na rota atual
    private var maxS = 0.0
    private var travelled = 0.0         // m de rotas anteriores (depois de recalcular)
    private var offCount = 0
    private var lastReroute = Date.distantPast
    private var rerouting = false
    private var arrivedAt: Date?
    private var requestId = 0

    private var routeId: UInt8 = 0
    private var origin = CLLocationCoordinate2D()
    private var windowEnd = 0.0
    private var sentLabel = ""
    private var frame: UInt8 = 0        // 0 = ainda sem origem

    // limites de velocidade e ruas: pedidos aos poucos, a medida que se avanca
    @Published private(set) var streetsNote = ""
    private var model = 0               // muda com cada rota, para ignorar respostas antigas
    private var limits: [Int] = []      // km/h em cada segmento
    private var limitsTo = 0.0
    private var limitsBusy = false
    private var limitsNext = Date.distantPast
    private var limitsWait = 30.0
    private var streets = Streets()
    private var streetsTo = 0.0
    private var streetsAt = 0.0
    private var streetsBusy = false
    private var streetsDirty = false
    private var streetsNext = Date.distantPast
    private var streetsWait = 20.0
    private var streetsId: UInt8 = 0

    private var simulating = false
    private var background: CLBackgroundActivitySession? // mantem a app a correr com o ecra desligado
    private var lastTick = Date.distantPast
    private var goal: SavedPlace?       // escolhido na placa, a espera de posicao
    private var goalId = 0

    init(board: BoardLink) {
        self.board = board
        super.init()
        manager.delegate = self
        manager.desiredAccuracy = kCLLocationAccuracyBest
        manager.activityType = .automotiveNavigation
        manager.pausesLocationUpdatesAutomatically = false
        manager.requestWhenInUseAuthorization()
        board.onReady = { [weak self] in self?.boardReady() }
        board.onGo = { [weak self] in self?.go($0) }
        board.onStop = { [weak self] in if self?.navigating == true { self?.stop() } }
    }

    var currentCoordinate: CLLocationCoordinate2D? { location?.coordinate }

    // MARK: Rota

    func plan(to item: MKMapItem) {
        destination = item
        preview = nil
        calculate(from: MKMapItem.forCurrentLocation()) { [weak self] r in self?.preview = r }
    }

    func clear() {
        requestId += 1
        busy = false
        destination = nil
        preview = nil
    }

    private func calculate(from source: MKMapItem, done: @escaping (MKRoute?) -> Void) {
        guard let destination else { return done(nil) }
        requestId += 1
        let id = requestId
        let rq = MKDirections.Request()
        rq.source = source
        rq.destination = destination
        rq.transportType = .automobile
        rq.highwayPreference = avoidHighways ? .avoid : .any
        rq.tollPreference = avoidTolls ? .avoid : .any
        busy = true
        MKDirections(request: rq).calculate { [weak self] response, error in
            DispatchQueue.main.async {
                guard let self, id == self.requestId else { return }
                self.busy = false
                if response?.routes.first == nil, !self.navigating {
                    self.message = "Não consegui calcular a rota. " + (error?.localizedDescription ?? "")
                }
                done(response?.routes.first)
            }
        }
    }

    // MARK: Navegacao

    func start(simulate: Bool) {
        guard let preview, let model = RouteModel(preview) else { return }
        goal = nil
        simulating = simulate
        travelled = 0
        arrivedAt = nil
        rerouting = false
        lastReroute = Date()
        navigating = true
        follow(model)
        keepRunning() // tambem na simulacao, para se poder testar com o ecra desligado
        manager.startUpdatingLocation()
        timer?.invalidate()
        timer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in self?.tick() }
        tick()
    }

    func stop() {
        timer?.invalidate()
        timer = nil
        navigating = false
        stopRunning()
        route = nil
        state = NavState()
        board.send(Packets.state(state))
        clear()
    }

    private func follow(_ r: RouteModel) {
        route = r
        model += 1
        limits = [Int](repeating: 0, count: r.coords.count)
        limitsTo = 0
        limitsBusy = false
        limitsNext = .distantPast
        limitsWait = 30
        streetsTo = 0
        streetsBusy = false
        streetsNext = .distantPast
        streetsWait = 20
        streetsDirty = true
        streetsNote = ""
        s = 0
        maxS = 0
        offCount = 0
        sentLabel = ""
        sendWindow()
    }

    // MARK: Segundo plano

    private func keepRunning() {
        manager.allowsBackgroundLocationUpdates = true
        manager.showsBackgroundLocationIndicator = true
        if background == nil { background = CLBackgroundActivitySession() }
    }

    private func stopRunning() {
        manager.allowsBackgroundLocationUpdates = false
        background?.invalidate()
        background = nil
    }

    // MARK: Destino escolhido na placa

    func sendFavorites() {
        board.send(Packets.favorites(home: PlaceSearch.quick(0) != nil, work: PlaceSearch.quick(1) != nil))
    }

    /// Calcula a rota a partir da posicao atual e arranca, mesmo com o telemovel bloqueado.
    private func go(_ which: UInt8) {
        guard let p = PlaceSearch.quick(which) else {
            return board.send(Packets.notice("Define primeiro a morada na app MotoNav"))
        }
        goal = p
        goalId += 1
        let id = goalId
        keepRunning()
        manager.startUpdatingLocation()
        if let l = location, Date().timeIntervalSince(l.timestamp) < 10, !simulating { return planGoal(from: l) }
        DispatchQueue.main.asyncAfter(deadline: .now() + 25) { [weak self] in
            guard let self, self.goalId == id, self.goal != nil else { return }
            self.goalFailed("Sem posição. Abre a app MotoNav no iPhone.")
        }
    }

    private func goalFailed(_ why: String) {
        goal = nil
        if !navigating { stopRunning() }
        board.send(Packets.notice(why))
    }

    private func planGoal(from l: CLLocation) {
        guard let p = goal else { return }
        goal = nil
        let before = destination
        destination = p.mapItem
        calculate(from: MKMapItem(placemark: MKPlacemark(coordinate: l.coordinate))) { [weak self] r in
            guard let self else { return }
            guard let r else {
                self.destination = before // continua com o que havia
                return self.goalFailed("Não consegui calcular a rota. Confirma a internet do iPhone.")
            }
            self.preview = r
            self.start(simulate: false)
        }
    }

    private func boardReady() {
        sentLabel = ""
        streetsDirty = true
        streetsNext = .distantPast
        streetsWait = 20
        sendFavorites()
        if navigating { sendWindow(); tick() } else { board.send(Packets.state(NavState())) }
    }

    /// Envia a parte da rota a nossa volta. A posicao seguinte usa a mesma origem.
    private func sendWindow() {
        guard let route else { return }
        routeId = routeId &+ 1
        let me = route.coordinate(at: s)
        let v = Geo.local(me, origin: origin)
        if frame == 0 || max(abs(v.x), abs(v.y)) > 20_000 { // so muda a origem quando tem de ser
            origin = me
            frame = frame == 255 ? 1 : frame + 1
            streetsDirty = true
        }
        windowEnd = min(route.total, s + 2600)
        let pts = route.window(from: s - 120, to: windowEnd, origin: origin, maxPoints: 200)
        Packets.route(id: routeId, points: pts).forEach(board.send)
    }

    private func updateLimits(_ route: RouteModel) {
        guard !limitsBusy, Date() >= limitsNext, !rerouting, arrivedAt == nil,
              limitsTo < route.total - 1, s > limitsTo - 5_000 else { return }
        limitsBusy = true
        let current = model
        SpeedLimits.load(route, from: max(limitsTo, s - 50)) { [weak self] spans, end in
            guard let self, self.model == current else { return }
            self.limitsBusy = false
            guard let spans else { // sem rede ou servico ocupado: insiste cada vez menos
                self.limitsNext = Date().addingTimeInterval(self.limitsWait)
                self.limitsWait = min(self.limitsWait * 2, 900)
                return
            }
            self.limitsWait = 30
            self.limitsTo = end
            for i in 0..<(route.cum.count - 1) {
                let mid = (route.cum[i] + route.cum[i + 1]) / 2
                if let x = spans.first(where: { mid >= $0.from && mid <= $0.to }) { self.limits[i] = x.kmh }
            }
        }
    }

    private func limit(_ route: RouteModel, at s: Double) -> Int {
        var lo = 0, hi = route.cum.count - 1
        while hi - lo > 1 {
            let mid = (lo + hi) / 2
            if route.cum[mid] <= s { lo = mid } else { hi = mid }
        }
        return limits.indices.contains(lo) ? limits[lo] : 0
    }

    /// As ruas so servem para a placa: sem ela ligada nao se pedem.
    private func updateStreets(_ route: RouteModel) {
        guard board.status == .ready else { return }
        if !streetsBusy, Date() >= streetsNext, !rerouting, arrivedAt == nil,
           streetsTo < route.total - 1, s > streetsTo - 1_200 {
            streetsBusy = true
            if streetsNote.isEmpty { streetsNote = "Ruas na placa: a carregar" }
            let current = model
            let from = max(streetsTo, s), to = min(route.total, from + 2_500)
            Streets.load(Streets.tiles(route, from: from, to: to)) { [weak self] ways, error in
                guard let self, self.model == current else { return }
                self.streetsBusy = false
                guard let ways else {
                    self.streetsNote = "Ruas na placa: " + (error ?? "falhou")
                    self.streetsNext = Date().addingTimeInterval(self.streetsWait)
                    self.streetsWait = min(self.streetsWait * 2, 600)
                    return
                }
                self.streetsWait = 20
                self.streetsTo = to
                self.streetsDirty = true
                self.streets.add(ways, near: route.coordinate(at: self.s))
            }
        }
        guard streetsDirty || abs(s - streetsAt) >= 300 else { return }
        streetsDirty = false
        streetsAt = s
        streetsId = streetsId &+ 1
        let pts = streets.near(route.coordinate(at: s + 250), origin: origin)
        if streetsTo > 0 {
            let n = pts.filter { $0.width == 0 }.count
            streetsNote = n == 0 ? "Ruas na placa: não há ruas aqui perto" : "Ruas na placa: \(n)"
        }
        Packets.streets(frame: frame, id: streetsId, points: pts, max: board.maxPacket).forEach(board.send)
    }

    private func tick() {
        guard navigating, let route else { return }
        lastTick = Date()
        if simulating { simulateStep(route) }

        var n = NavState()
        n.active = true
        n.rerouting = rerouting
        let fresh = location.map { Date().timeIntervalSince($0.timestamp) < 6 } ?? false
        n.noGPS = !fresh

        var here = route.coordinate(at: s)
        if let loc = location, fresh {
            // procura perto de onde iamos; so depois na rota inteira
            var m = route.match(loc.coordinate, from: s - 150, to: s + 400, course: loc.speed > 2 ? loc.course : -1,
                                expected: s + max(0, loc.speed))
            if (m?.distance ?? .infinity) > 60 { m = route.match(loc.coordinate) ?? m }
            let limit = max(35, min(80, loc.horizontalAccuracy * 1.5))
            if let m, m.distance <= limit {
                s = m.s
                here = m.coordinate
                n.onRoute = true
                offCount = 0
                maxS = max(maxS, s)
                if maxS - s > 90 { offCount = 3 } // andamos para tras
            } else {
                here = loc.coordinate
                offCount += 1
            }
            n.speedKmh = max(0, loc.speed) * 3.6
            n.heading = n.onRoute ? route.bearing(from: s, to: min(route.total, s + 12)) : max(0, loc.course)
            if n.onRoute, s > route.total - 13 { n.heading = route.bearing(from: route.total - 12, to: route.total) }
            if offCount >= 3 { reroute(from: loc) }
        }

        let next = route.next(at: s)
        n.kind = next.kind
        n.angle = next.angle
        n.exitNumber = next.exitNumber
        n.distance = max(0, (s < next.s ? next.s : next.end) - s) // dentro da rotunda: ate a saida
        n.remaining = route.total - s
        n.remainingTime = route.travelTime * n.remaining / max(route.total, 1)
        n.eta = Date().addingTimeInterval(n.remainingTime)
        n.progress = (travelled + s) / max(travelled + route.total, 1)

        if arrivedAt == nil, n.onRoute, n.remaining < 25 { arrivedAt = Date() }
        n.arrived = arrivedAt != nil

        if s > windowEnd - 1800, windowEnd < route.total { sendWindow() }
        var p = Geo.local(here, origin: origin)
        if hypot(p.x, p.y) > 30_000 {
            sendWindow()
            p = Geo.local(here, origin: origin)
        }
        updateLimits(route)
        updateStreets(route)
        n.limit = n.onRoute ? limit(route, at: s) : 0
        n.frame = frame
        n.routeId = routeId
        n.x = p.x
        n.y = p.y

        state = n
        label = next.label
        if label != sentLabel { board.send(Packets.street(label)); if board.status == .ready { sentLabel = label } }
        board.send(Packets.state(n))

        if let a = arrivedAt, Date().timeIntervalSince(a) > 20 { stop() }
    }

    private func reroute(from loc: CLLocation) {
        guard !simulating, !rerouting, arrivedAt == nil, Date().timeIntervalSince(lastReroute) > 10 else { return }
        rerouting = true
        lastReroute = Date()
        let done = travelled + maxS
        calculate(from: MKMapItem(placemark: MKPlacemark(coordinate: loc.coordinate))) { [weak self] r in
            guard let self, self.navigating else { return }
            self.rerouting = false
            if let r, let model = RouteModel(r) {
                self.travelled = done
                self.follow(model)
            }
        }
        // sem rede a resposta pode nunca chegar: permite nova tentativa
        DispatchQueue.main.asyncAfter(deadline: .now() + 20) { [weak self] in self?.rerouting = false }
    }

    /// Percorre a rota sozinho, para testar na secretaria.
    private func simulateStep(_ route: RouteModel) {
        let next = route.next(at: s).s
        let speed = next - s < 60 ? 7.0 : 15.0
        let ns = min(route.total, s + speed)
        location = CLLocation(coordinate: route.coordinate(at: ns), altitude: 0, horizontalAccuracy: 5,
                              verticalAccuracy: 5, course: route.bearing(from: max(0, ns - 5), to: ns + 5),
                              speed: speed, timestamp: Date())
    }

    // MARK: Localizacao

    func locationManagerDidChangeAuthorization(_ m: CLLocationManager) {
        switch m.authorizationStatus {
        case .authorizedAlways, .authorizedWhenInUse:
            locationDenied = false
            // "Sempre": para uma rota pedida na placa poder arrancar com a app em segundo plano
            if m.authorizationStatus == .authorizedWhenInUse { m.requestAlwaysAuthorization() }
            m.startUpdatingLocation()
        case .denied, .restricted: locationDenied = true
        default: break
        }
    }

    func locationManager(_ m: CLLocationManager, didUpdateLocations l: [CLLocation]) {
        guard let last = l.last, last.horizontalAccuracy >= 0, last.horizontalAccuracy < 100 else { return }
        if goal != nil, Date().timeIntervalSince(last.timestamp) < 10 { planGoal(from: last) }
        if !(navigating && simulating) {
            location = last
            // em segundo plano o temporizador pode atrasar-se: a posicao tambem faz avancar
            if navigating, Date().timeIntervalSince(lastTick) > 1.5 { tick() }
        }
    }

    func locationManager(_ m: CLLocationManager, didFailWithError error: Error) {}
}
