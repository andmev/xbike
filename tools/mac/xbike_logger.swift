import CoreBluetooth
import Foundation
setvbuf(stdout, nil, _IOLBF, 0)
func hex(_ d: Data?) -> String { (d ?? Data()).map{ String(format:"%02x",$0) }.joined(separator:" ") }
var t0 = Date(); var phase = "prep"
func T() -> String { String(format:"%7.1f", Date().timeIntervalSince(t0)) }
func log(_ s: String) { print("\(T()) [\(phase)] \(s)") }
func say(_ s: String) { let p = Process(); p.executableURL = URL(fileURLWithPath: "/usr/bin/say"); p.arguments = ["-v","Lesya", s]; try? p.run() }
let phases: [(Double, String, String)] = [
  (0,   "P01_min_steady",  "Етап 1. Ручка опору на мінімум. Крути рівно, приблизно шістдесят обертів."),
  (35,  "P02_knob_up",     "Етап 2. Не змінюючи темп, повільно крути ручку опору до максимуму."),
  (65,  "P03_knob_max",    "Етап 3. Тримай максимум і той самий темп."),
  (85,  "P04_knob_down",   "Етап 4. Повільно поверни ручку на мінімум."),
  (115, "P05_grips_stop",  "Етап 5. Зупинись. Тримайся долонями за датчики пульсу."),
  (140, "P06_grips_pedal", "Етап 6. Крути педалі і далі тримайся за датчики."),
  (165, "P07_mode_x5",     "Етап 7. Зупинись. Натискай кнопку MODE раз на п'ять секунд. П'ять разів."),
  (195, "P08_set_x5",      "Етап 8. Натискай кнопку SET раз на п'ять секунд. П'ять разів."),
  (225, "P09_set_hold",    "Етап 9. Затисни кнопку SET на три секунди."),
  (240, "P10_reset_1",     "Етап 10. Один раз натисни RESET."),
  (255, "P11_reset_hold",  "Етап 11. Затисни RESET на три секунди."),
  (270, "P12_fast",        "Етап 12. Крути швидко двадцять секунд."),
  (295, "P13_slow",        "Етап 13. Крути дуже повільно, двадцять секунд."),
  (320, "P14_idle",        "Етап 14. Зупинись і нічого не роби. Тридцять секунд."),
  (355, "P15_end",         "Готово. Дякую, можна відпочити.")]
class P: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
  var m: CBCentralManager!; var bike: CBPeripheral?; var last = [String: Data](); var counts = [String: Int]()
  var started = false; var writables = [String: CBCharacteristic]()
  override init(){ super.init(); m = CBCentralManager(delegate: self, queue: nil) }
  func centralManagerDidUpdateState(_ c: CBCentralManager) { if c.state == .poweredOn { log("scanning"); c.scanForPeripherals(withServices: [CBUUID(string:"1826")], options: nil) } }
  func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData a: [String: Any], rssi: NSNumber) {
    guard bike == nil else { return }; bike = p; p.delegate = self; c.stopScan(); c.connect(p); log("found rssi \(rssi)") }
  func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) { log("CONNECTED"); p.discoverServices(nil) }
  func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
    log("DISCONNECTED \(error?.localizedDescription ?? "")"); bike = nil; c.scanForPeripherals(withServices: [CBUUID(string:"1826")], options: nil) }
  func peripheral(_ p: CBPeripheral, didDiscoverServices e: Error?) { for s in p.services ?? [] { p.discoverCharacteristics(nil, for: s) } }
  func key(_ ch: CBCharacteristic) -> String { "\(ch.service?.uuid.uuidString.prefix(8) ?? "")/\(ch.uuid.uuidString.prefix(8))" }
  func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
    if s.uuid.uuidString.hasPrefix("F000FFC0") { return } // TI firmware-update service: never touch
    for ch in s.characteristics ?? [] {
      if ch.properties.contains(.notify) || ch.properties.contains(.indicate) { p.setNotifyValue(true, for: ch) }
      if ch.properties.contains(.read) { p.readValue(for: ch) }
      if ch.properties.contains(.write) || ch.properties.contains(.writeWithoutResponse) { writables[key(ch)] = ch }
    }
    if !started && writables["FFF0/FFF2"] != nil {
      started = true
      DispatchQueue.main.asyncAfter(deadline: .now()+2) { self.probeFitShow() }
      DispatchQueue.main.asyncAfter(deadline: .now()+8) { self.runScript() }
    }
  }
  func fs(_ body: [UInt8]) -> Data { var x: UInt8 = 0; for b in body { x ^= b }; return Data([0x02] + body + [x, 0x03]) }
  func probeFitShow() {
    guard let ch = writables["FFF0/FFF2"], let p = bike else { return }
    let qs: [[UInt8]] = [[0x50,0x00],[0x50,0x01],[0x50,0x02],[0x50,0x03],[0x50,0x04],[0x51],[0x42]]
    for (i,q) in qs.enumerated() { DispatchQueue.main.asyncAfter(deadline: .now()+Double(i)*0.6) {
      let d = self.fs(q); log("FITSHOW QUERY -> \(hex(d))")
      p.writeValue(d, for: ch, type: ch.properties.contains(.write) ? .withResponse : .withoutResponse) } }
  }
  func runScript() {
    t0 = Date()
    for (t, name, text) in phases { DispatchQueue.main.asyncAfter(deadline: .now()+t) { phase = name; log("===== \(name) ====="); say(text) } }
    DispatchQueue.main.asyncAfter(deadline: .now()+365) { log("counts \(self.counts)"); exit(0) }
  }
  func u16(_ v: [UInt8], _ i: Int) -> Int { Int(v[i]) | Int(v[i+1]) << 8 }
  func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
    let k = key(ch); let d = ch.value ?? Data(); let v = [UInt8](d); counts[k, default: 0] += 1
    var dec = ""
    if k == "1826/2AD2", v.count >= 2 {
      let f = u16(v, 0)
      if f == 0x0b54 && v.count >= 19 { dec = String(format:"  => spd %.2f cad %.1f dist %d pwr %d kcal %d hr %d t %d", Double(u16(v,2))/100, Double(u16(v,4))/2, Int(v[6]) | Int(v[7])<<8 | Int(v[8])<<16, Int(Int16(truncatingIfNeeded: u16(v,9))), u16(v,11), Int(v[16]), u16(v,17)) }
      else if f == 0x0021 && v.count >= 4 { dec = "  => resistance \(Int16(truncatingIfNeeded: u16(v,2)))" }
    }
    if last[k] != d { last[k] = d; log("\(k) \(hex(d))\(dec)") }
  }
}
let p = P(); RunLoop.main.run()
