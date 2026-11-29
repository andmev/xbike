import CoreBluetooth
import Foundation
setvbuf(stdout, nil, _IOLBF, 0)
func hex(_ d: Data?) -> String { (d ?? Data()).map{ String(format:"%02x",$0) }.joined(separator:" ") }
class P: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
  var m: CBCentralManager!; var bike: CBPeripheral?; var notifCount = [CBUUID:Int]()
  override init(){ super.init(); m = CBCentralManager(delegate: self, queue: nil) }
  func centralManagerDidUpdateState(_ c: CBCentralManager) {
    print("BT state", c.state.rawValue)
    if c.state == .poweredOn { print("scanning..."); c.scanForPeripherals(withServices: nil, options: [CBCentralManagerScanOptionAllowDuplicatesKey: true]) }
  }
  var adv = 0
  func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData a: [String: Any], rssi: NSNumber) {
    let name = (a[CBAdvertisementDataLocalNameKey] as? String) ?? p.name ?? ""
    let svcs = (a[CBAdvertisementDataServiceUUIDsKey] as? [CBUUID]) ?? []
    guard name.lowercased().contains("xbike") || svcs.contains(CBUUID(string:"1826")) else { return }
    adv += 1
    if bike == nil {
      print("FOUND", name, "rssi", rssi, "id", p.identifier, "svcs", svcs, "mfg", hex(a[CBAdvertisementDataManufacturerDataKey] as? Data), "svcData", (a[CBAdvertisementDataServiceDataKey] as? [CBUUID:Data])?.mapValues{hex($0)} ?? [:])
      bike = p; p.delegate = self; c.stopScan(); c.connect(p, options: nil)
    }
  }
  func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) { print("CONNECTED"); p.discoverServices(nil) }
  func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) { print("FAIL", error ?? "") ; bike = nil; c.scanForPeripherals(withServices: nil, options: nil) }
  func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) { print(Date(), "DISCONNECTED", error?.localizedDescription ?? "") ; bike = nil; c.scanForPeripherals(withServices: nil, options: [CBCentralManagerScanOptionAllowDuplicatesKey: true]) }
  func peripheral(_ p: CBPeripheral, didDiscoverServices e: Error?) { for s in p.services ?? [] { print("SERVICE", s.uuid); p.discoverCharacteristics(nil, for: s) } }
  func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
    for ch in s.characteristics ?? [] {
      print("  CHAR", s.uuid, ch.uuid, "props", ch.properties.rawValue)
      if ch.properties.contains(.read) { p.readValue(for: ch) }
      if ch.properties.contains(.notify) || ch.properties.contains(.indicate) { p.setNotifyValue(true, for: ch) }
    }
  }
  func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
    let n = (notifCount[ch.uuid] ?? 0) + 1; notifCount[ch.uuid] = n
    if n <= 3 || n % 20 == 0 { print(Date(), "VAL", ch.service?.uuid.uuidString ?? "", ch.uuid, "#\(n)", hex(ch.value), error?.localizedDescription ?? "") }
  }
}
let p = P()
let secs = Double(CommandLine.arguments.dropFirst().first ?? "60") ?? 60
RunLoop.main.run(until: Date().addingTimeInterval(secs))
print("adverts seen", p.adv, "notif counts", p.notifCount.map{"\($0.key): \($0.value)"})
