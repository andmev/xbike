import CoreBluetooth
import Foundation
setvbuf(stdout, nil, _IOLBF, 0)
func hex(_ d: Data?) -> String { (d ?? Data()).map{ String(format:"%02x",$0) }.joined(separator:" ") }
let CP = CBUUID(string:"2AD9"), IBD = CBUUID(string:"2AD2"), ST = CBUUID(string:"2ADA")
class P: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
  var m: CBCentralManager!; var bike: CBPeripheral?; var cp: CBCharacteristic?
  override init(){ super.init(); m = CBCentralManager(delegate: self, queue: nil) }
  func centralManagerDidUpdateState(_ c: CBCentralManager) { if c.state == .poweredOn { c.scanForPeripherals(withServices: [CBUUID(string:"1826")], options: nil) } }
  func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData a: [String: Any], rssi: NSNumber) {
    guard bike == nil else { return }; print("found", p.name ?? "", rssi); bike = p; p.delegate = self; c.stopScan(); c.connect(p) }
  func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) { print("connected"); p.discoverServices([CBUUID(string:"1826")]) }
  func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) { print(Date(), "DISCONNECTED") }
  func peripheral(_ p: CBPeripheral, didDiscoverServices e: Error?) { for s in p.services ?? [] { p.discoverCharacteristics([CP, IBD, ST], for: s) } }
  func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
    for ch in s.characteristics ?? [] { p.setNotifyValue(true, for: ch); if ch.uuid == CP { cp = ch } }
    DispatchQueue.main.asyncAfter(deadline: .now()+3) { self.run() }
  }
  func w(_ b: [UInt8], _ label: String) { print(Date(), "WRITE", label, hex(Data(b))); bike?.writeValue(Data(b), for: cp!, type: .withResponse) }
  func run() {
    let steps: [(Double, [UInt8], String)] = [
      (0, [0x00], "request control"), (2, [0x07], "start/resume"),
      (4, [0x04, 50], "resistance 5.0 (uint8 x0.1)"),
      (14, [0x04, 120], "resistance 12.0 (uint8 x0.1)"),
      (24, [0x04, 0x1e, 0x00], "resistance 3.0 (sint16 x0.1)"),
      (34, [0x05, 0x96, 0x00], "target power 150W (ERG)"),
      (46, [0x04, 30], "resistance 3.0 back")]
    for (t, b, l) in steps { DispatchQueue.main.asyncAfter(deadline: .now()+t) { self.w(b, l) } }
  }
  func peripheral(_ p: CBPeripheral, didWriteValueFor ch: CBCharacteristic, error: Error?) { if let e = error { print("write error", e.localizedDescription) } }
  var last = Date.distantPast
  func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
    let v = [UInt8](ch.value ?? Data())
    if ch.uuid == CP || ch.uuid == ST { print(Date(), ch.uuid == CP ? "CP-RESP" : "STATUS", hex(ch.value)); return }
    if ch.uuid == IBD, v.count >= 2 {
      let flags = UInt16(v[0]) | UInt16(v[1]) << 8
      if flags == 0x0021, v.count >= 4 { print(Date(), "resistance field", Int16(bitPattern: UInt16(v[2]) | UInt16(v[3]) << 8)) }
      else if flags == 0x0b54, v.count >= 19, Date().timeIntervalSince(last) > 2 {
        last = Date()
        let spd = Double(UInt16(v[2]) | UInt16(v[3]) << 8)/100, cad = Double(UInt16(v[4]) | UInt16(v[5]) << 8)/2
        let pwr = Int16(bitPattern: UInt16(v[9]) | UInt16(v[10]) << 8)
        print(Date(), String(format:"speed %.1f km/h cadence %.0f rpm power %d W", spd, cad, pwr))
      }
    }
  }
}
let p = P(); RunLoop.main.run(until: Date().addingTimeInterval(65))
