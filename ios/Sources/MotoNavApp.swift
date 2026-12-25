import SwiftUI

@main
struct MotoNavApp: App {
    @StateObject private var board: BoardLink
    @StateObject private var nav: NavEngine
    @StateObject private var search: PlaceSearch
    private let pictures: Pictures

    init() {
        let b = BoardLink()
        _board = StateObject(wrappedValue: b)
        pictures = Pictures(board: b)
        // criados ja, e nao com o ecra: a app tambem pode ser aberta em segundo plano
        let n = NavEngine(board: b), s = PlaceSearch()
        s.onQuickChange = { [weak n] in n?.sendFavorites() }
        _nav = StateObject(wrappedValue: n)
        _search = StateObject(wrappedValue: s)
    }

    var body: some Scene {
        WindowGroup {
            ContentView()
                .environmentObject(board)
                .environmentObject(nav)
                .environmentObject(search)
        }
    }
}
