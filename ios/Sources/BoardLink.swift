import Combine
import CoreBluetooth
import Foundation

/// Ligacao Bluetooth a placa. Tudo corre na thread principal.
final class BoardLink: NSObject, ObservableObject, CBCentralManagerDelegate, CBPeripheralDelegate {
    enum Status { case off, denied, searching, connecting, ready, needsForget }

    @Published private(set) var status: Status = .off
    @Published private(set) var notificationsShared = true
    /// Chamado quando a placa fica pronta (tambem depois de uma quebra de ligacao).
    var onReady: (() -> Void)?
    /// A placa pede uma capa ou uma foto.
    var onRequest: ((Data) -> Void)?
    /// Foi escolhido um favorito na placa: 0 = casa, 1 = trabalho.
    var onGo: ((UInt8) -> Void)?
    var onStop: (() -> Void)?

    private let service = CBUUID(string: "7A1E0001-5C0B-4E6F-9B52-4D4F544F4E56")
    private let rxUUID = CBUUID(string: "7A1E0002-5C0B-4E6F-9B52-4D4F544F4E56")
    private let txUUID = CBUUID(string: "7A1E0003-5C0B-4E6F-9B52-4D4F544F4E56")
    private let savedKey = "boardIdentifier"

    private var central: CBCentralManager!
    private var peripheral: CBPeripheral?
    private var rx: CBCharacteristic?
    private var queue: [Data] = []
    private var later: [UInt8: [Data]] = [:] // fotos, ruas e capas: so quando nao ha nada mais urgente
    private var writing = false

    override init() {
        super.init()
        // com identificador, o iOS volta a abrir a app se a tiver fechado e a placa aparecer
        central = CBCentralManager(delegate: self, queue: .main,
                                   options: [CBCentralManagerOptionRestoreIdentifierKey: "pt.motonav.board"])
    }

    // MARK: Envio

    func send(_ packet: Data) {
        guard status == .ready else { return }
        // um estado novo substitui o que ainda esteja a espera
        if packet.first == 1 { queue.removeAll { $0.first == 1 } }
        if let type = packet.first, Self.laterOrder.contains(type) {
            let bytes = [UInt8](packet)
            // a primeira parte (ou "sem imagem") substitui o que ainda la estiver
            if (type == 6 ? bytes[3] : bytes[2]) == 0 { later[type] = [] }
            later[type, default: []].append(packet)
        } else {
            queue.append(packet)
        }
        pump()
    }

    private static let laterOrder: [UInt8] = [9, 6, 8]

    /// Tamanho maximo de um pacote nesta ligacao.
    var maxPacket: Int { min(244, max(20, peripheral?.maximumWriteValueLength(for: .withoutResponse) ?? 180)) }

    private func nextPacket() -> Data? {
        if !queue.isEmpty { return queue.removeFirst() }
        for t in Self.laterOrder {
            if var l = later[t], !l.isEmpty {
                let d = l.removeFirst()
                later[t] = l
                return d
            }
        }
        return nil
    }

    private func pump() {
        guard !writing, let p = peripheral, let c = rx, p.state == .connected, let d = nextPacket() else { return }
        writing = true
        p.writeValue(d, for: c, type: .withResponse)
    }

    func peripheral(_ p: CBPeripheral, didWriteValueFor c: CBCharacteristic, error: Error?) {
        writing = false
        if let error { print("Escrita falhou:", error.localizedDescription) }
        pump()
    }

    // MARK: Ligacao

    func retry() {
        guard central.state == .poweredOn else { return }
        if let p = peripheral { central.cancelPeripheralConnection(p) }
        reset()
        connect()
    }

    private func reset() {
        peripheral = nil
        rx = nil
        queue.removeAll()
        later.removeAll()
        writing = false
    }

    private func connect() {
        // 1. a placa pode ja estar ligada ao iPhone (notificacoes e musica)
        if let p = central.retrieveConnectedPeripherals(withServices: [service]).first {
            return attach(p)
        }
        // 2. placa ja conhecida: o iOS liga-se assim que ela aparecer
        if let s = UserDefaults.standard.string(forKey: savedKey), let id = UUID(uuidString: s),
           let p = central.retrievePeripherals(withIdentifiers: [id]).first {
            attach(p)
        }
        // 3. e procurar, para o caso de ser a primeira vez
        if peripheral == nil { status = .searching }
        central.scanForPeripherals(withServices: [service])
    }

    private func attach(_ p: CBPeripheral) {
        peripheral = p
        p.delegate = self
        status = .connecting
        central.connect(p)
    }

    func centralManager(_ c: CBCentralManager, willRestoreState dict: [String: Any]) {
        // a ligacao e retomada em connect(), quando o Bluetooth ficar pronto
        guard let p = (dict[CBCentralManagerRestoredStatePeripheralsKey] as? [CBPeripheral])?.first else { return }
        peripheral = p
        p.delegate = self
    }

    func centralManagerDidUpdateState(_ c: CBCentralManager) {
        switch c.state {
        case .poweredOn: connect()
        case .unauthorized: reset(); status = .denied
        default: reset(); status = .off
        }
    }

    func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral,
                        advertisementData: [String: Any], rssi: NSNumber) {
        guard peripheral == nil || peripheral?.state != .connected else { return }
        if peripheral?.identifier == p.identifier { return } // ja estamos a ligar a esta
        if let old = peripheral { c.cancelPeripheralConnection(old) }
        attach(p)
    }

    func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) {
        guard p === peripheral else { return }
        c.stopScan()
        UserDefaults.standard.set(p.identifier.uuidString, forKey: savedKey)
        notificationsShared = p.ancsAuthorized
        p.discoverServices([service])
    }

    func centralManager(_ c: CBCentralManager, didUpdateANCSAuthorizationFor p: CBPeripheral) {
        notificationsShared = p.ancsAuthorized
    }

    func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
        guard p === peripheral else { return }
        reset()
        DispatchQueue.main.asyncAfter(deadline: .now() + 2) { [weak self] in
            guard let self, self.peripheral == nil, self.central.state == .poweredOn else { return }
            self.connect()
        }
    }

    func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
        guard p === peripheral else { return }
        reset()
        attach(p) // fica pendente ate a placa voltar, mesmo em segundo plano
    }

    func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        guard let s = p.services?.first(where: { $0.uuid == service }) else {
            status = .needsForget // o iPhone ainda se lembra da versao antiga da placa
            return
        }
        p.discoverCharacteristics([rxUUID, txUUID], for: s)
    }

    func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
        guard let c = s.characteristics?.first(where: { $0.uuid == rxUUID }) else {
            status = .needsForget
            return
        }
        rx = c
        status = .ready
        if let tx = s.characteristics?.first(where: { $0.uuid == txUUID }) { p.setNotifyValue(true, for: tx) }
        onReady?()
    }

    func peripheral(_ p: CBPeripheral, didUpdateNotificationStateFor c: CBCharacteristic, error: Error?) {
        // so depois de a placa nos poder responder
        if c.uuid == txUUID, c.isNotifying { send(Packets.hello) }
    }

    func peripheral(_ p: CBPeripheral, didUpdateValueFor c: CBCharacteristic, error: Error?) {
        guard c.uuid == txUUID, let d = c.value else { return }
        let b = [UInt8](d)
        if b.count >= 2, b[0] == 5 { onGo?(b[1]) } else if b.first == 6 { onStop?() } else { onRequest?(d) }
    }

    func peripheral(_ p: CBPeripheral, didModifyServices invalidated: [CBService]) {
        rx = nil
        queue.removeAll()
        later.removeAll()
        writing = false
        status = .connecting
        p.discoverServices([service])
    }
}
