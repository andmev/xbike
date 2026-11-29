import CoreBluetooth
import Foundation
setvbuf(stdout, nil, _IOLBF, 0)
func hex(_ d: Data?) -> String { (d ?? Data()).map{ String(format:"%02x",$0) }.joined(separator:" ") }
let CP = CBUUID(string:"2AD9"), IBD = CBUUID(string:"2AD2")
var t0 = Date()
func ts() -> String { String(format:"%6.1f", Date().timeIntervalSince(t0)) }
class P: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
  var m: CBCentralManager!; var bike: CBPeripheral?; var cp: CBCharacteristic?; var started = false
  var lastRaw = [CBUUID: Data](); var lastPrint = Date.distantPast; var res: Int16 = -1
  override init(){ super.init(); m = CBCentralManager(delegate: self, queue: nil) }
  func centralManagerDidUpdateState(_ c: CBCentralManager) { if c.state == .poweredOn { c.scanForPeripherals(withServices: [CBUUID(string:"1826")], options: nil) } }
  func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData a: [String: Any], rssi: NSNumber) {
    guard bike == nil else { return }; bike = p; p.delegate = self; c.stopScan(); c.connect(p) }
  func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) { print("connected"); p.discoverServices(nil) }
  func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) { print(ts(), "DISCONNECTED") }
  func peripheral(_ p: CBPeripheral, didDiscoverServices e: Error?) { for s in p.services ?? [] { p.discoverCharacteristics(nil, for: s) } }
  func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
    for ch in s.characteristics ?? [] {
      if ch.properties.contains(.notify) || ch.properties.contains(.indicate) { p.setNotifyValue(true, for: ch) }
      if ch.uuid == CP { cp = ch }
    }
    if cp != nil && !started { started = true; DispatchQueue.main.asyncAfter(deadline: .now()+2) { self.run() } }
  }
  func w(_ b: [UInt8], _ label: String) { print(ts(), ">>> WRITE", label, "[\(hex(Data(b)))]"); bike?.writeValue(Data(b), for: cp!, type: .withResponse) }
  func run() {
    t0 = Date(); print("=== TEST START ===")
    let steps: [(Double, [UInt8], String)] = [
      (-1.5, [0x00], "request control"), (-0.7, [0x07], "start"),
      (0, [0x04, 10], "PHASE resistance 1 (u8)"),
      (20, [0x04, 250], "PHASE resistance 25 (u8 250)"),
      (30, [0x04, 0xfa, 0x00], "  resistance 25 (s16 250)"),
      (40, [0x04, 10], "PHASE resistance 1"),
      (60, [0x04, 25], "PHASE resistance 25 (u8 raw 25)"),
      (70, [0x04, 0x19, 0x00], "  resistance 25 (s16 raw 25)"),
      (80, [0x04, 10], "PHASE resistance 1"),
      (100, [0x05, 50, 0], "PHASE ERG 50 W"),
      (120, [0x05, 0x2c, 0x01], "PHASE ERG 300 W"),
      (140, [0x04, 10], "PHASE back to resistance 1")]
    for (t, b, l) in steps { DispatchQueue.main.asyncAfter(deadline: .now()+1.5+t) { if t == steps[2].0 { t0 = Date() }; self.w(b, l) } }
  }
  func u16(_ v: [UInt8], _ i: Int) -> Int { Int(v[i]) | Int(v[i+1]) << 8 }
  func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
    let d = ch.value ?? Data(); let v = [UInt8](d)
    if ch.uuid == CP { print(ts(), "    CP response", hex(d)); return }
    if ch.uuid == IBD, v.count >= 2 {
      let flags = u16(v, 0)
      if flags == 0x0021, v.count >= 4 { let r = Int16(truncatingIfNeeded: u16(v, 2)); if r != res { print(ts(), "    RESISTANCE FIELD ->", r); res = r } ; return }
      if flags == 0x0b54, v.count >= 19, Date().timeIntervalSince(lastPrint) >= 2 {
        lastPrint = Date()
        print(ts(), String(format:"speed %5.1f  cad %3.0f  power %4d W  kcal %3d  HR %3d  time %4ds",
          Double(u16(v,2))/100, Double(u16(v,4))/2, Int(Int16(truncatingIfNeeded: u16(v,9))), u16(v,11), Int(v[16]), u16(v,17)))
      }
      return
    }
    // any other characteristic: print when the raw value changes
    if ch.uuid.uuidString == "2ACE" { return }
    if lastRaw[ch.uuid] != d { lastRaw[ch.uuid] = d; print(ts(), "    other", ch.service?.uuid.uuidString ?? "", ch.uuid.uuidString, hex(d)) }
  }
}
let p = P(); RunLoop.main.run(until: Date().addingTimeInterval(160))
