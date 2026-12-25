import MapKit
import SwiftUI

struct ContentView: View {
    @EnvironmentObject var board: BoardLink
    @EnvironmentObject var nav: NavEngine
    @EnvironmentObject var search: PlaceSearch
    @State private var camera: MapCameraPosition = .userLocation(fallback: .automatic)
    @FocusState private var typing: Bool

    private enum Saving { case home, work }
    @State private var saving: Saving?    // a proxima morada escolhida fica guardada
    @State private var oneTouch = false   // destino rapido: arranca sozinho quando houver rota
    @State private var countdown = 0
    @State private var opening = 0        // ignora respostas de partilhas antigas
    private let second = Timer.publish(every: 1, on: .main, in: .common).autoconnect()

    var body: some View {
        VStack(spacing: 0) {
            boardStatus
            if !nav.navigating { searchField }
            if !nav.navigating && nav.destination == nil && saving == nil && search.text.isEmpty { quickButtons; pasteButton }
            ZStack(alignment: .bottom) {
                map
                if !nav.navigating && (typing || !search.text.isEmpty) { suggestions }
                else { panel }
            }
        }
        .onChange(of: nav.preview) { _, r in
            guard let r else { return }
            if oneTouch { oneTouch = false; countdown = 5 } // da tempo para cancelar
            let b = r.polyline.boundingMapRect
            withAnimation { camera = .rect(b.insetBy(dx: -b.width * 0.25, dy: -b.height * 0.5)) }
        }
        .onChange(of: nav.navigating) { _, on in
            camera = on ? .userLocation(followsHeading: true, fallback: .automatic) : .userLocation(fallback: .automatic)
        }
        .onOpenURL { openShared($0) }
        .onReceive(second) { _ in
            guard countdown > 0 else { return }
            countdown -= 1
            if countdown == 0, nav.preview != nil, !nav.navigating { nav.start(simulate: false) }
        }
        .alert("MotoNav", isPresented: Binding(get: { nav.message != nil }, set: { if !$0 { nav.message = nil } })) {
            Button("OK", role: .cancel) {}
        } message: { Text(nav.message ?? "") }
    }

    private var map: some View {
        Map(position: $camera) {
            UserAnnotation()
            if let r = nav.preview { MapPolyline(r.polyline).stroke(.blue, lineWidth: 6) }
        }
        .onTapGesture { typing = false; stopCountdown() }
        .overlay(alignment: .topLeading) { if nav.navigating { speed } }
    }

    private var speed: some View {
        VStack(spacing: 8) {
            Text("\(Int(nav.state.speedKmh.rounded()))")
                .font(.title.bold()).monospacedDigit().foregroundStyle(.white)
                .frame(width: 64, height: 64)
                .background(Circle().fill(nav.state.speeding ? Color.red : Color.black.opacity(0.8)))
            if nav.state.limit > 0 {
                Text("\(nav.state.limit)")
                    .font(.title3.bold()).foregroundStyle(.black)
                    .frame(width: 56, height: 56)
                    .background(Circle().fill(.white))
                    .overlay(Circle().strokeBorder(.red, lineWidth: 7))
            }
        }
        .padding()
    }

    // MARK: Destinos rapidos

    private var quickButtons: some View {
        HStack {
            quickButton(search.home, "Casa", "house.fill", .home)
            quickButton(search.work, "Trabalho", "briefcase.fill", .work)
        }
        .padding(.horizontal).padding(.bottom, 8)
    }

    // MARK: Google Maps

    private var pasteButton: some View {
        Button {
            let p = UIPasteboard.general
            if let t = p.string ?? p.url?.absoluteString { openShared(t) } else { nav.message = "Primeiro copia um sítio no Google Maps: Partilhar > Copiar." }
        } label: {
            Label("Colar do Google Maps", systemImage: "doc.on.clipboard").frame(maxWidth: .infinity)
        }
        .buttonStyle(.bordered).controlSize(.large)
        .padding(.horizontal).padding(.bottom, 8)
    }

    /// Vindo de um atalho na folha de partilha: motonav://ir?u=https://maps.app.goo.gl/...
    private func openShared(_ url: URL) {
        let s = url.absoluteString
        guard let r = s.range(of: "u=") else { return }
        let link = String(s[r.upperBound...])
        openShared(link.contains("://") ? link : link.removingPercentEncoding ?? link)
    }

    private func openShared(_ text: String) {
        guard !nav.navigating else { nav.message = "Termina a navegação antes de escolher outro destino."; return }
        stopCountdown()
        nav.clear()
        saving = nil
        typing = false
        search.text = ""
        opening += 1
        let id = opening
        SharedLink.resolve(text) { found in
            guard id == opening, nav.destination == nil, !nav.navigating else { return }
            switch found {
            case .place(let p): choose(p.mapItem)
            case .failed(let why): nav.message = why
            case .search(let q):
                nav.message = "A partilha não traz a posição exata. Escolhe o sítio na lista."
                search.near(nav.currentCoordinate)
                search.text = q
            }
        }
    }

    private func quickButton(_ p: SavedPlace?, _ name: String, _ icon: String, _ kind: Saving) -> some View {
        Button {
            if let p { choose(p.mapItem, start: true) } else { define(kind) }
        } label: {
            Label(p == nil ? "Definir " + name.lowercased() : name, systemImage: icon).frame(maxWidth: .infinity)
        }
        .buttonStyle(.bordered).controlSize(.large)
        .contextMenu { Button("Mudar a morada") { define(kind) } }
    }

    private func define(_ kind: Saving) {
        saving = kind
        search.text = ""
        typing = true
    }

    private func stopCountdown() {
        oneTouch = false
        countdown = 0
    }

    private var hint: String {
        switch saving {
        case .home?: return "Qual é a morada de casa?"
        case .work?: return "Qual é a morada do trabalho?"
        case nil: return "Para onde vamos?"
        }
    }

    // MARK: Estado da placa

    private var boardStatus: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack {
                Circle().fill(board.status == .ready ? .green : .orange).frame(width: 10, height: 10)
                Text(statusText).font(.subheadline)
                Spacer()
                if board.status != .ready { Button("Tentar de novo") { board.retry() }.font(.subheadline) }
            }
            if nav.navigating && board.status == .ready && !nav.streetsNote.isEmpty {
                Text(nav.streetsNote).font(.footnote).foregroundStyle(.secondary)
            }
            if board.status == .ready && !board.notificationsShared {
                Text("Para veres chamadas e mensagens: Definições > Bluetooth > MotoNav > Partilhar notificações do sistema.")
                    .font(.footnote).foregroundStyle(.secondary)
            }
            if nav.locationDenied {
                Text("Sem acesso à localização. Ativa em Definições > Apps > MotoNav > Localização.")
                    .font(.footnote).foregroundStyle(.red)
            }
        }
        .padding(.horizontal).padding(.vertical, 8)
    }

    private var statusText: String {
        switch board.status {
        case .off: return "Bluetooth desligado"
        case .denied: return "Sem permissão para usar o Bluetooth"
        case .searching: return "À procura da placa"
        case .connecting: return "A ligar à placa"
        case .ready: return "Placa ligada"
        case .needsForget: return "Esquece a MotoNav em Definições > Bluetooth e tenta de novo"
        }
    }

    // MARK: Pesquisa

    private var searchField: some View {
        HStack {
            TextField(hint, text: $search.text)
                .textFieldStyle(.roundedBorder)
                .focused($typing)
                .submitLabel(.search)
                .autocorrectionDisabled()
            if typing || saving != nil || !search.text.isEmpty {
                Button("Cancelar") { search.text = ""; typing = false; saving = nil }
            }
        }
        .padding(.horizontal).padding(.bottom, 8)
        .onChange(of: typing) { _, on in if on { search.near(nav.currentCoordinate) } }
    }

    private var suggestions: some View {
        List {
            if search.text.isEmpty {
                if !search.favorites.isEmpty {
                    Section("Favoritos") {
                        ForEach(search.favorites) { p in
                            Button { choose(p.mapItem, start: true) } label: { Label(p.name, systemImage: "star.fill") }
                                .swipeActions { Button("Tirar", role: .destructive) { search.toggleFavorite(p) } }
                        }
                    }
                }
                Section("Recentes") {
                    ForEach(search.recents.filter { !search.isFavorite($0) }) { p in
                        Button(p.name) { choose(p.mapItem) }
                            .swipeActions { Button("Apagar", role: .destructive) { search.forget(p) } }
                    }
                }
            } else {
                ForEach(search.results, id: \.self) { r in
                    Button {
                        search.resolve(r) { item in
                            if let item { choose(item) } else { nav.message = "Não encontrei esse local." }
                        }
                    } label: {
                        VStack(alignment: .leading) {
                            Text(r.title)
                            if !r.subtitle.isEmpty { Text(r.subtitle).font(.footnote).foregroundStyle(.secondary) }
                        }
                    }
                }
            }
        }
        .foregroundStyle(.primary)
    }

    private func choose(_ item: MKMapItem, start: Bool = false) {
        stopCountdown()
        search.text = ""
        typing = false
        if let kind = saving {
            saving = nil
            if kind == .home { search.setHome(PlaceSearch.place(item)) } else { search.setWork(PlaceSearch.place(item)) }
            return
        }
        search.remember(item)
        oneTouch = start
        nav.plan(to: item)
    }

    // MARK: Painel de baixo

    @ViewBuilder private var panel: some View {
        if nav.navigating {
            VStack(spacing: 10) {
                Text(distance(nav.state.distance)).font(.system(size: 44, weight: .semibold)).monospacedDigit()
                Text(nav.state.rerouting ? "A recalcular a rota" : nav.label).font(.title3).multilineTextAlignment(.center)
                Text("\(time(nav.state.remainingTime)), \(distance(nav.state.remaining))").foregroundStyle(.secondary)
                Button(role: .destructive) { nav.stop() } label: { Text("Terminar").frame(maxWidth: .infinity) }
                    .buttonStyle(.borderedProminent).controlSize(.large)
            }
            .card()
        } else if nav.destination != nil {
            VStack(spacing: 10) {
                HStack {
                    Text(nav.destination?.name ?? "Destino").font(.headline)
                    if let d = nav.destination {
                        let p = PlaceSearch.place(d)
                        Button { stopCountdown(); search.toggleFavorite(p) } label: {
                            Image(systemName: search.isFavorite(p) ? "star.fill" : "star")
                        }
                        .accessibilityLabel(search.isFavorite(p) ? "Tirar dos favoritos" : "Guardar nos favoritos")
                    }
                }
                if let r = nav.preview {
                    Text("\(time(r.expectedTravelTime)), \(distance(r.distance))").foregroundStyle(.secondary)
                } else if nav.busy { ProgressView() }
                Toggle("Evitar autoestradas", isOn: $nav.avoidHighways).onChange(of: nav.avoidHighways) { _, _ in replan() }
                Toggle("Evitar portagens", isOn: $nav.avoidTolls).onChange(of: nav.avoidTolls) { _, _ in replan() }
                Button { stopCountdown(); nav.start(simulate: false) } label: { Text(countdown > 0 ? "Iniciar (\(countdown))" : "Iniciar").frame(maxWidth: .infinity) }
                    .buttonStyle(.borderedProminent).controlSize(.large).disabled(nav.preview == nil)
                HStack {
                    Button("Simular viagem") { stopCountdown(); nav.start(simulate: true) }.disabled(nav.preview == nil)
                    Spacer()
                    Button("Cancelar") { stopCountdown(); nav.clear() }
                }
            }
            .card()
        } else {
            // obrigatorio: as ruas e os limites mostrados na placa sao do OpenStreetMap
            Link("Ruas e limites: © colaboradores do OpenStreetMap",
                 destination: URL(string: "https://www.openstreetmap.org/copyright")!)
                .font(.caption2).foregroundStyle(.secondary)
                .padding(.horizontal, 8).padding(.vertical, 4)
                .background(.regularMaterial, in: Capsule())
                .padding(.bottom, 28) // acima da indicacao legal da Apple
        }
    }

    private func replan() { stopCountdown(); if let d = nav.destination { nav.plan(to: d) } }

    private func distance(_ m: Double) -> String {
        if m < 1000 { return "\(Int((m / 10).rounded()) * 10) m" }
        return String(format: m < 10_000 ? "%.1f km" : "%.0f km", locale: Locale(identifier: "pt_PT"), m / 1000)
    }

    private func time(_ s: Double) -> String {
        let m = Int((s / 60).rounded())
        return m < 60 ? "\(m) min" : "\(m / 60) h \(m % 60) min"
    }
}

private extension View {
    func card() -> some View {
        padding()
            .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 20))
            .padding()
    }
}
