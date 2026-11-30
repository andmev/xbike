// xbike_check: Bluetooth side of the hardware-in-the-loop bench.
// Finds the bridge (advertises CSC 0x1816 and Cycling Power 0x1818), connects, subscribes to
// CSC Measurement 0x2A5B, Cycling Power Measurement 0x2A63, Battery Level 0x2A19 and Battery Level Status 0x2BED,
// reads Device Information, and prints one JSON object per line: events ("event": ...) and notifications ("char": ...).
// The "found" event carries the advertised TX Power Level (docs/apple-ble-compliance.md A5).
// Build with tools/hil/build.sh (needs an app bundle for the Bluetooth permission); run via tools/hil/run.py.
import CoreBluetooth
import Foundation

setvbuf(stdout, nil, _IOLBF, 0)

let usage = """
xbike_check [--name <text>] [--duration <seconds>] [--out <file>] [--scan-timeout <seconds>] [--help]

  Scans for a peripheral that advertises both Cycling Speed and Cadence (0x1816) and Cycling Power (0x1818).
  --name <text>          also require the advertised name to contain <text> (case-insensitive)
  --duration <seconds>   keep listening this long after the subscriptions are active (default 60)
  --out <file>           also write every JSON line to this file (it is replaced)
  --scan-timeout <s>     give up if no matching peripheral is found or connected in this time (default 90)

Output, one JSON object per line on stdout:
  {"event":"scanning"|"found"|"connected"|"device_info"|"subscribed"|"finished"|"error", ...}
  {"t":<unix seconds>,"char":"2A5B","hex":"0205001004","revs":5,"evt":1040,"cadence_rpm":null|<number>}
  {"t":...,"char":"2A63","hex":"...","power":<W>,"revs":...,"evt":...,"cadence_rpm":...}
  {"t":...,"char":"2A19","hex":"5a","battery":90}
  {"t":...,"char":"2BED","hex":"00c100","battery_present":true,"wired_power":"no","charge_state":
   "discharging_active","charge_level":"good",...}   Battery Level Status, decoded (BAS 1.1)
  "found" also has "tx_power" (dBm, null when not advertised) and "connectable".
  cadence_rpm is computed like a collector does: delta revolutions * 1024 * 60 / delta event time, both as
  uint16 differences (wrap-safe), against the previous notification of the same characteristic; null when no time
  passed. Exit code 0 after a normal run, 2 on error.
"""

var optName: String? = nil
var optDuration = 60.0
var optOut: String? = nil
var optScanTimeout = 90.0
do {
  var it = CommandLine.arguments.dropFirst().makeIterator()
  while let a = it.next() {
    switch a {
    case "--help", "-h": print(usage); exit(0)
    case "--name": optName = it.next()
    case "--duration": optDuration = Double(it.next() ?? "") ?? optDuration
    case "--out": optOut = it.next()
    case "--scan-timeout": optScanTimeout = Double(it.next() ?? "") ?? optScanTimeout
    default: FileHandle.standardError.write(("unknown option " + a + "\n").data(using: .utf8)!); print(usage); exit(2)
    }
  }
}

var outHandle: FileHandle? = nil
if let path = optOut {
  FileManager.default.createFile(atPath: path, contents: nil)
  outHandle = FileHandle(forWritingAtPath: path)
}

func emit(_ obj: [String: Any]) {
  guard let data = try? JSONSerialization.data(withJSONObject: obj, options: [.sortedKeys, .withoutEscapingSlashes]),
        var line = String(data: data, encoding: .utf8) else { return }
  line += "\n"
  print(line, terminator: "")
  outHandle?.write(line.data(using: .utf8)!)
}
func fail(_ message: String) -> Never {
  emit(["event": "error", "message": message, "t": Date().timeIntervalSince1970])
  exit(2)
}
func hex(_ d: Data) -> String { d.map { String(format: "%02x", $0) }.joined() }
func le16(_ b: [UInt8], _ i: Int) -> UInt16 { UInt16(b[i]) | (UInt16(b[i + 1]) << 8) }

let svcCSC = CBUUID(string: "1816"), svcCPS = CBUUID(string: "1818"), svcBat = CBUUID(string: "180F")
let svcDIS = CBUUID(string: "180A")
let chCSC = CBUUID(string: "2A5B"), chCPS = CBUUID(string: "2A63"), chBat = CBUUID(string: "2A19")
let chBLS = CBUUID(string: "2BED")
let disNames: [String: String] = ["2A29": "manufacturer", "2A24": "model", "2A25": "serial", "2A26": "firmware",
                                  "2A27": "hardware", "2A28": "software", "2A23": "system_id", "2A50": "pnp_id"]

/// Crank fields of a CSC Measurement (flags u8: bit0 wheel data = 6 bytes, bit1 crank data).
func decodeCSC(_ b: [UInt8]) -> (revs: UInt16, evt: UInt16)? {
  guard b.count >= 1 else { return nil }
  var i = 1
  if b[0] & 0x01 != 0 { i += 6 }
  guard b[0] & 0x02 != 0, b.count >= i + 4 else { return nil }
  return (le16(b, i), le16(b, i + 2))
}
/// Power and crank fields of a Cycling Power Measurement (flags u16, power s16, optional fields in flag order).
func decodeCPS(_ b: [UInt8]) -> (power: Int, crank: (revs: UInt16, evt: UInt16)?)? {
  guard b.count >= 4 else { return nil }
  let flags = le16(b, 0)
  let power = Int(Int16(bitPattern: le16(b, 2)))
  var i = 4
  if flags & 0x0001 != 0 { i += 1 }
  if flags & 0x0004 != 0 { i += 2 }
  if flags & 0x0010 != 0 { i += 6 }
  if flags & 0x0020 != 0, b.count >= i + 4 { return (power, (le16(b, i), le16(b, i + 2))) }
  return (power, nil)
}

/// Battery Level Status (Bluetooth Battery Service 1.1): flags u8, power state u16, then the optional
/// identifier u16, battery level u8 and additional status u8 in flag order.
func decodeBLS(_ b: [UInt8]) -> [String: Any]? {
  guard b.count >= 3 else { return nil }
  let flags = b[0], ps = le16(b, 1)
  let yesNo = ["no", "yes", "unknown", "rfu"]
  var r: [String: Any] = [
    "flags": Int(flags), "power_state": Int(ps),
    "battery_present": ps & 0x0001 != 0,
    "wired_power": yesNo[Int((ps >> 1) & 3)],
    "wireless_power": yesNo[Int((ps >> 3) & 3)],
    "charge_state": ["unknown", "charging", "discharging_active", "discharging_inactive"][Int((ps >> 5) & 3)],
    "charge_level": ["unknown", "good", "low", "critical"][Int((ps >> 7) & 3)],
    "charging_type": Int((ps >> 9) & 7),
    "charging_fault": Int((ps >> 12) & 7),
  ]
  var i = 3
  if flags & 0x01 != 0 { if b.count >= i + 2 { r["identifier"] = Int(le16(b, i)) }; i += 2 }
  if flags & 0x02 != 0 { if b.count > i { r["level"] = Int(b[i]) }; i += 1 }
  if flags & 0x04 != 0, b.count > i { r["additional_status"] = Int(b[i]) }
  return r
}

class Check: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
  var central: CBCentralManager!
  var bike: CBPeripheral?
  var prev: [CBUUID: (revs: UInt16, evt: UInt16)] = [:]
  var notifying = Set<CBUUID>()
  var subscribedSent = false
  var pendingDiscover = 0
  var wanted = Set<CBUUID>()   // notify characteristics found so far (we asked the Mac to subscribe)
  var graceStarted = false
  var finished = false

  override init() {
    super.init()
    central = CBCentralManager(delegate: self, queue: nil)
    DispatchQueue.main.asyncAfter(deadline: .now() + optScanTimeout) { [self] in
      if !subscribedSent { fail("no matching bridge found and subscribed within \(Int(optScanTimeout)) s") }
    }
  }

  func centralManagerDidUpdateState(_ c: CBCentralManager) {
    switch c.state {
    case .poweredOn:
      emit(["event": "scanning", "t": Date().timeIntervalSince1970])
      c.scanForPeripherals(withServices: nil, options: [CBCentralManagerScanOptionAllowDuplicatesKey: false])
    case .unauthorized: fail("Bluetooth permission denied: allow XbikeCheck in System Settings > Privacy > Bluetooth")
    case .poweredOff: fail("Bluetooth is off")
    case .unsupported: fail("Bluetooth unsupported")
    default: break
    }
  }

  func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData a: [String: Any],
                      rssi: NSNumber) {
    guard bike == nil else { return }
    let svcs = (a[CBAdvertisementDataServiceUUIDsKey] as? [CBUUID]) ?? []
    guard svcs.contains(svcCSC), svcs.contains(svcCPS) else { return }
    let name = (a[CBAdvertisementDataLocalNameKey] as? String) ?? p.name ?? ""
    if let want = optName, !name.lowercased().contains(want.lowercased()) { return }
    let tx = (a[CBAdvertisementDataTxPowerLevelKey] as? NSNumber).map { $0.intValue as Any } ?? NSNull()
    let connectable = (a[CBAdvertisementDataIsConnectable] as? NSNumber)?.boolValue ?? false
    emit(["event": "found", "name": name, "rssi": rssi.intValue, "id": p.identifier.uuidString,
          "tx_power": tx, "connectable": connectable, "t": Date().timeIntervalSince1970])
    bike = p
    p.delegate = self
    c.stopScan()
    c.connect(p, options: nil)
  }

  func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) {
    emit(["event": "connected", "t": Date().timeIntervalSince1970])
    p.discoverServices([svcCSC, svcCPS, svcBat, svcDIS])
  }
  func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
    fail("connect failed: \(error?.localizedDescription ?? "unknown")")
  }
  func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
    if finished { return }
    emit(["event": "disconnected", "message": error?.localizedDescription ?? "", "t": Date().timeIntervalSince1970])
    if subscribedSent { finish(code: 2) } else { fail("disconnected before the subscriptions were active") }
  }

  func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
    if let e = error { fail("service discovery: \(e.localizedDescription)") }
    let list = p.services ?? []
    pendingDiscover = list.count
    for s in list { p.discoverCharacteristics(nil, for: s) }
    if list.isEmpty { fail("the bridge has none of the expected services") }
  }

  func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
    for ch in s.characteristics ?? [] {
      if ch.uuid == chCSC || ch.uuid == chCPS || ch.uuid == chBat || ch.uuid == chBLS {
        wanted.insert(ch.uuid)
        p.setNotifyValue(true, for: ch)
      }
      // The battery level and status are read once as well: a notification comes only on a change.
      if ch.uuid == chBat || ch.uuid == chBLS || disNames[ch.uuid.uuidString] != nil { p.readValue(for: ch) }
    }
    pendingDiscover -= 1
    maybeSubscribed()
  }

  // `subscribed` goes out when every service is discovered and every subscription asked for is active.
  // (It used to go out as soon as CSC and CPS were active; the battery service is discovered a little
  // later, so the event said battery=false although the bridge has the Battery Service.) If a
  // characteristic is still missing 3 s after CSC and CPS are active, it is reported as it is.
  func maybeSubscribed() {
    guard !subscribedSent, notifying.contains(chCSC), notifying.contains(chCPS) else { return }
    if pendingDiscover > 0 || !wanted.isSubset(of: notifying) {
      if !graceStarted {
        graceStarted = true
        DispatchQueue.main.asyncAfter(deadline: .now() + 3) { [self] in sendSubscribed() }
      }
      return
    }
    sendSubscribed()
  }

  func sendSubscribed() {
    guard !subscribedSent, !finished else { return }
    subscribedSent = true
    emit(["event": "subscribed", "battery": notifying.contains(chBat), "battery_status": notifying.contains(chBLS),
          "t": Date().timeIntervalSince1970])
    DispatchQueue.main.asyncAfter(deadline: .now() + optDuration) { [self] in finish(code: 0) }
  }

  func peripheral(_ p: CBPeripheral, didUpdateNotificationStateFor ch: CBCharacteristic, error: Error?) {
    if let e = error { fail("subscribe \(ch.uuid): \(e.localizedDescription)") }
    if ch.isNotifying { notifying.insert(ch.uuid) }
    maybeSubscribed()
  }

  func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
    let now = Date().timeIntervalSince1970
    guard let data = ch.value else { return }
    let b = [UInt8](data)
    if let key = disNames[ch.uuid.uuidString] {
      let text = String(data: data, encoding: .utf8) ?? hex(data)
      emit(["event": "device_info", "field": key, "value": text, "hex": hex(data), "t": now])
      return
    }
    guard ch.isNotifying || ch.uuid == chBat || ch.uuid == chBLS else { return }  // a read value counts here
    var rec: [String: Any] = ["t": now, "char": ch.uuid.uuidString, "hex": hex(data)]
    func crankFields(_ c: (revs: UInt16, evt: UInt16)?) {
      guard let c = c else { return }
      rec["revs"] = Int(c.revs)
      rec["evt"] = Int(c.evt)
      if let p0 = prev[ch.uuid] {
        let dRevs = Double(c.revs &- p0.revs), dTime = Double(c.evt &- p0.evt)
        rec["cadence_rpm"] = dTime == 0 ? NSNull() : (dRevs * 1024.0 * 60.0 / dTime) as Any
      } else {
        rec["cadence_rpm"] = NSNull()
      }
      prev[ch.uuid] = c
    }
    if ch.uuid == chCSC {
      crankFields(decodeCSC(b))
    } else if ch.uuid == chCPS {
      if let d = decodeCPS(b) { rec["power"] = d.power; crankFields(d.crank) }
    } else if ch.uuid == chBat, let level = b.first {
      rec["battery"] = Int(level)
    } else if ch.uuid == chBLS, let d = decodeBLS(b) {
      rec.merge(d) { a, _ in a }
    }
    emit(rec)
  }

  func finish(code: Int32) {
    finished = true
    emit(["event": "finished", "t": Date().timeIntervalSince1970])
    if let p = bike { central.cancelPeripheralConnection(p) }
    outHandle?.synchronizeFile()
    exit(code)
  }
}

let check = Check()
signal(SIGINT, SIG_IGN)
let sigint = DispatchSource.makeSignalSource(signal: SIGINT, queue: .main)
sigint.setEventHandler { check.finish(code: 0) }
sigint.resume()
RunLoop.main.run()
