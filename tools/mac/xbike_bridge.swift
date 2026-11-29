// Test bridge: Xbike MAX (FTMS) -> standard Cycling Speed & Cadence sensor (0x1816)
import CoreBluetooth
import Foundation
setvbuf(stdout, nil, _IOLBF, 0)
func ts() -> String { let f = DateFormatter(); f.dateFormat = "HH:mm:ss"; return f.string(from: Date()) }

let CSC_SVC = CBUUID(string: "1816"), CSC_MEAS = CBUUID(string: "2A5B"), CSC_FEAT = CBUUID(string: "2A5C"), SENS_LOC = CBUUID(string: "2A5D")
let BAT_SVC = CBUUID(string: "180F"), BAT_LVL = CBUUID(string: "2A19")
let FTMS = CBUUID(string: "1826"), IBD = CBUUID(string: "2AD2")

final class Bridge: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate, CBPeripheralManagerDelegate {
  var central: CBCentralManager!; var pm: CBPeripheralManager!
  var bike: CBPeripheral?; var meas: CBMutableCharacteristic!
  var cadence = 0.0, revs = 0.0, lastEvent: UInt16 = 0, lastIntRevs: UInt16 = 0
  var lastUpdate = Date(), lastBikeData = Date.distantPast, subscribers = 0, sent = 0
  override init() {
    super.init()
    central = CBCentralManager(delegate: self, queue: nil)
    pm = CBPeripheralManager(delegate: self, queue: nil)
    Timer.scheduledTimer(withTimeInterval: 1.0, repeats: true) { _ in self.tick() }
    Timer.scheduledTimer(withTimeInterval: 10.0, repeats: true) { _ in
      print(ts(), String(format: "status: bike %@, cadence %.0f rpm, crank revs %d, Watch subscribed %d, sent %d",
        self.bike?.state == .connected ? "connected" : "NOT connected", self.cadence, Int(self.revs), self.subscribers, self.sent)) }
  }
  // ---- bike side (central)
  func centralManagerDidUpdateState(_ c: CBCentralManager) { if c.state == .poweredOn { scan() } }
  func scan() { print(ts(), "searching for Xbike MAX..."); central.scanForPeripherals(withServices: [FTMS], options: nil) }
  func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData a: [String: Any], rssi: NSNumber) {
    guard bike == nil else { return }
    print(ts(), "found", p.name ?? "?", "rssi", rssi); bike = p; p.delegate = self; c.stopScan(); c.connect(p)
  }
  func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) { print(ts(), "bike connected"); p.discoverServices([FTMS]) }
  func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) { bike = nil; scan() }
  func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
    print(ts(), "bike DISCONNECTED", error?.localizedDescription ?? ""); bike = nil; cadence = 0
    DispatchQueue.main.asyncAfter(deadline: .now() + 1) { self.scan() }
  }
  func peripheral(_ p: CBPeripheral, didDiscoverServices e: Error?) { for s in p.services ?? [] { p.discoverCharacteristics([IBD], for: s) } }
  func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
    for ch in s.characteristics ?? [] where ch.uuid == IBD { p.setNotifyValue(true, for: ch) }
  }
  func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
    let v = [UInt8](ch.value ?? Data()); guard v.count >= 6 else { return }
    let flags = Int(v[0]) | Int(v[1]) << 8
    guard flags & 0x01 == 0, flags & 0x04 != 0 else { return }   // need speed present (bit0=0) and cadence (bit2)
    cadence = Double(Int(v[4]) | Int(v[5]) << 8) / 2.0; lastBikeData = Date()
  }
  // ---- Watch side (peripheral)
  func peripheralManagerDidUpdateState(_ p: CBPeripheralManager) {
    guard p.state == .poweredOn else { print(ts(), "peripheral state", p.state.rawValue); return }
    meas = CBMutableCharacteristic(type: CSC_MEAS, properties: [.notify], value: nil, permissions: [])
    let feat = CBMutableCharacteristic(type: CSC_FEAT, properties: [.read], value: Data([0x02, 0x00]), permissions: [.readable]) // crank data supported
    let loc = CBMutableCharacteristic(type: SENS_LOC, properties: [.read], value: Data([0x06]), permissions: [.readable])       // right crank
    let svc = CBMutableService(type: CSC_SVC, primary: true); svc.characteristics = [meas, feat, loc]
    let bat = CBMutableService(type: BAT_SVC, primary: true)
    bat.characteristics = [CBMutableCharacteristic(type: BAT_LVL, properties: [.read], value: Data([100]), permissions: [.readable])]
    p.add(svc); p.add(bat)
    p.startAdvertising([CBAdvertisementDataLocalNameKey: "Xbike Cadence", CBAdvertisementDataServiceUUIDsKey: [CSC_SVC]])
  }
  func peripheralManagerDidStartAdvertising(_ p: CBPeripheralManager, error: Error?) {
    print(ts(), error == nil ? "advertising as 'Xbike Cadence' (Cycling Speed & Cadence sensor)" : "advertise error \(error!)")
  }
  func peripheralManager(_ p: CBPeripheralManager, central: CBCentral, didSubscribeTo c: CBCharacteristic) { subscribers += 1; print(ts(), "WATCH SUBSCRIBED to cadence", central.identifier) }
  func peripheralManager(_ p: CBPeripheralManager, central: CBCentral, didUnsubscribeFrom c: CBCharacteristic) { subscribers -= 1; print(ts(), "watch unsubscribed") }
  // ---- conversion: integrate cadence into crank revolutions + event time (1/1024 s)
  func tick() {
    let now = Date(); let dt = now.timeIntervalSince(lastUpdate); lastUpdate = now
    if now.timeIntervalSince(lastBikeData) > 3 { cadence = 0 }
    let before = revs; revs += cadence / 60.0 * dt
    let ir = UInt16(truncatingIfNeeded: Int(revs))
    if ir != lastIntRevs, cadence > 0 {
      // time at which the last whole revolution happened, interpolated inside this tick
      let frac = (revs - Double(Int(revs))) / max(revs - before, 1e-6)
      let eventTime = now.timeIntervalSince1970 - frac * dt
      lastEvent = UInt16(truncatingIfNeeded: Int(eventTime * 1024)); lastIntRevs = ir
    }
    guard subscribers > 0, meas != nil else { return }
    let d = Data([0x02, UInt8(ir & 0xff), UInt8(ir >> 8), UInt8(lastEvent & 0xff), UInt8(lastEvent >> 8)])
    if pm.updateValue(d, for: meas, onSubscribedCentrals: nil) { sent += 1 }
  }
}
let b = Bridge()
RunLoop.main.run()
