import Combine
import Foundation
import MapKit

struct SavedPlace: Codable, Identifiable, Equatable {
    var name: String
    var latitude: Double
    var longitude: Double
    var id: String { "\(name)|\(latitude)|\(longitude)" }

    var mapItem: MKMapItem {
        let i = MKMapItem(placemark: MKPlacemark(coordinate: CLLocationCoordinate2D(latitude: latitude, longitude: longitude)))
        i.name = name
        return i
    }
}

final class PlaceSearch: NSObject, ObservableObject, MKLocalSearchCompleterDelegate {
    @Published var text = "" {
        didSet {
            if text.isEmpty { results = [] } else { completer.queryFragment = text }
        }
    }
    @Published private(set) var results: [MKLocalSearchCompletion] = []
    @Published private(set) var recents: [SavedPlace] = []
    @Published private(set) var favorites: [SavedPlace] = []
    @Published private(set) var home: SavedPlace?
    @Published private(set) var work: SavedPlace?
    private let completer = MKLocalSearchCompleter()

    override init() {
        super.init()
        completer.delegate = self
        completer.resultTypes = [.address, .pointOfInterest]
        recents = Self.load("recents") ?? []
        favorites = Self.load("favorites") ?? []
        home = Self.load("home")
        work = Self.load("work")
    }

    /// Casa (0) ou trabalho (1), tambem quando a app corre em segundo plano.
    static func quick(_ which: UInt8) -> SavedPlace? { load(which == 0 ? "home" : "work") }

    private static func load<T: Decodable>(_ key: String) -> T? {
        guard let d = UserDefaults.standard.data(forKey: key) else { return nil }
        return try? JSONDecoder().decode(T.self, from: d)
    }

    private static func save<T: Encodable>(_ value: T, _ key: String) {
        if let d = try? JSONEncoder().encode(value) { UserDefaults.standard.set(d, forKey: key) }
    }

    // MARK: Destinos rapidos

    static func place(_ item: MKMapItem) -> SavedPlace {
        let c = item.placemark.coordinate
        return SavedPlace(name: item.name ?? "Destino", latitude: c.latitude, longitude: c.longitude)
    }

    /// Chamado quando muda a casa ou o trabalho.
    var onQuickChange: (() -> Void)?

    func setHome(_ p: SavedPlace) { home = p; Self.save(p, "home"); onQuickChange?() }
    func setWork(_ p: SavedPlace) { work = p; Self.save(p, "work"); onQuickChange?() }

    func isFavorite(_ p: SavedPlace) -> Bool { favorites.contains(p) }

    func toggleFavorite(_ p: SavedPlace) {
        if isFavorite(p) { favorites.removeAll { $0 == p } } else { favorites.append(p) }
        Self.save(favorites, "favorites")
    }

    func forget(_ p: SavedPlace) {
        recents.removeAll { $0 == p }
        Self.save(recents, "recents")
    }

    func near(_ c: CLLocationCoordinate2D?) {
        guard let c else { return }
        completer.region = MKCoordinateRegion(center: c, latitudinalMeters: 60_000, longitudinalMeters: 60_000)
    }

    func resolve(_ c: MKLocalSearchCompletion, done: @escaping (MKMapItem?) -> Void) {
        MKLocalSearch(request: MKLocalSearch.Request(completion: c)).start { r, _ in
            DispatchQueue.main.async { done(r?.mapItems.first) }
        }
    }

    func remember(_ item: MKMapItem) {
        let p = Self.place(item)
        recents.removeAll { $0 == p }
        recents.insert(p, at: 0)
        recents = Array(recents.prefix(12))
        Self.save(recents, "recents")
    }

    func completerDidUpdateResults(_ c: MKLocalSearchCompleter) {
        results = text.isEmpty ? [] : c.results
    }

    func completer(_ c: MKLocalSearchCompleter, didFailWithError error: Error) { results = [] }
}
