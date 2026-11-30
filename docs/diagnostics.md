# Diagnostics over Bluetooth

The bridge has no cable in normal use, so it reports its health through a read-only Bluetooth service
(docs/firmware-architecture.md 5.7). Anyone in range can read it while the bridge advertises or is connected; it
needs no pairing and contains nothing personal (counters, reset reasons, the event journal). Nothing in it can be
written.

The bridge advertises only while it is ACTIVE (after two pedal revolutions within 10 s, architecture 3.4). Pedal
first, then connect.

## Services at a glance

| Service | UUID | Characteristics |
|---|---|---|
| Cycling Speed and Cadence | `0x1816` | Measurement `0x2A5B` (notify), Feature `0x2A5C` (read), Sensor Location `0x2A5D` (read) |
| Cycling Power | `0x1818` | Measurement `0x2A63` (notify), Feature `0x2A65` (read), Sensor Location `0x2A5D` (read) |
| Battery | `0x180F` | Battery Level `0x2A19` (read, notify), Battery Level Status `0x2BED` (read, notify, indicate; layout in `docs/apple-ble-compliance.md`) |
| Device Information | `0x180A` | Manufacturer `0x2A29` = `xbike`, Model `0x2A24` = `XIAO nRF52840 bridge`, Serial Number `0x2A25` (16 hex digits from the chip ID), Hardware Revision `0x2A27` = `xiao_ble/nrf52840`, Firmware Revision `0x2A26`, Software Revision `0x2A28` = `NCS 3.4.2` |
| **Diagnostics** | `d74d0001-454d-4ffa-975d-351f2bcbeb86` | Status, Firmware version, Journal (below) |

## Diagnostics UUIDs

A random 128-bit base was generated once (`d74d82e2-454d-4ffa-975d-351f2bcbeb86`, version-4 UUID) and its first
16 bits replaced by a small number. These UUIDs are fixed forever; new characteristics take the next free number.

| Number | UUID | What | Properties |
|---|---|---|---|
| `0x0001` | `d74d0001-454d-4ffa-975d-351f2bcbeb86` | the Diagnostics service | primary service |
| `0x0002` | `d74d0002-454d-4ffa-975d-351f2bcbeb86` | Status | read, 32 bytes |
| `0x0003` | `d74d0003-454d-4ffa-975d-351f2bcbeb86` | Firmware version | read, UTF-8 text |
| `0x0004` | `d74d0004-454d-4ffa-975d-351f2bcbeb86` | Journal | read, 0 to 512 bytes |

All three are plain reads without encryption. Values longer than one ATT packet (20 bytes at the default MTU) are
read in pieces by the central (Read Blob); macOS and iOS do this by themselves. The bridge takes the snapshot when
the first piece is read, so one read always returns one consistent record.

## Status (`d74d0002-...`), layout version 1

32 bytes, little-endian. The first byte is the layout version: a reader must check it and refuse versions it does
not know. A new field is only ever appended with a new version number.

| Offset | Type | Field | Meaning |
|---|---|---|---|
| 0 | u8 | layout version | `1` |
| 1 | u8 | reset reason | why this boot started: 0 power-on, 1 RESET pin, 2 software, 3 watchdog, 4 fault, 5 wake from System OFF, 6 unknown; **255 = not available** (only before the firmware has started its providers) |
| 2 | u16 | reserved | 0 |
| 4 | u32 | uptime | seconds since this boot |
| 8 | u32 | events lost | events dropped because the app thread's queue was full (architecture 3.3) |
| 12 | u32 | command overflows | core commands dropped because one event produced too many |
| 16 | u32 | journal dropped | journal records overwritten in the RAM ring |
| 20 | u32 | notifications skipped | measurement notifications not sent (`-ENOTCONN`, `-ENOMEM`, other); harmless because the counters inside are cumulative (B1) |
| 24 | u32 | advertising start failures | failed `bt_le_adv_start` calls; each is retried after 1 s (B4) |
| 28 | u32 | notifications sent | measurement notifications handed to the stack |

Counters count since boot and saturate rather than wrap in practice (at 2 notifications per second a u32 lasts
68 years).

## Firmware version (`d74d0003-...`)

The same text as Device Information Firmware Revision `0x2A26`: the git tag without the leading `v` (for example
`0.3.0` or `0.3.0-rc.1`), `<tag>-<n>-g<hash>` between tags, a bare commit hash when the build had no tags, and
`0.0.0-dev` when the build could not run git (local container builds from a worktree). A `-dirty` suffix means the
build had uncommitted changes. It is fixed when the build is configured (`-DXBIKE_FW_VERSION=<text>` overrides it).

## Journal (`d74d0004-...`)

The bytes of `Journal::serialize()` (firmware/core/include/xbike/journal.h): the core's journal as of the last event
the bridge handled. After a reboot it starts with the records the store kept in flash (at most 50 per day are
persisted, the newest 57 to 64 survive a reboot), then the records of this boot. The bridge publishes a copy for
this characteristic after each event, so a read never sees a half-updated journal.

- Header, 4 bytes: format version (`1`), record count, dropped count (saturates at 255), reserved.
- Then `count` records of 8 bytes, oldest first: u32 uptime seconds, u8 type, u8 arg8, u16 arg16 (little-endian).
- One attribute holds at most 512 bytes, so at most 63 of the 64 records are returned: the newest ones.
- Record types (fixed forever): 1 Boot (arg8 = reset reason), 2 SafeModeEntered, 3 LevelSet (arg8 level, arg16
  origin: 0 Home, 2 Button (one record when the level settles, 10 s after the last step), 3 Confirm (a press closed
  LEVEL? or CHECK LEVEL)), 4 TrustStateChanged (arg8 state, arg16 reason), 5 CoastEstimate (arg8 level, arg16 packed estimate),
  6 BatteryState (arg8 state, arg16 mV), 7 LowBatteryShutdown (arg16 mV), 8 FlashWriteDeferred,
  9 PulseQueueOverflow (arg16 count), 10 ThreadState and 11 MatterState (optional Apple Home track only; never
  written by the product build), 12 PowerClampHigh (arg16 cadence),
  13 WatchdogReset, 14 SettingsProblem, 15 CrashPc, 16 CrashLr, 17 CrashFaultHigh, 18 JournalSuppressed (all
  described below), 19 BootloaderRequested (both buttons held 10 s: the device restarts into the UF2 bootloader). Show any other type as "unknown", never fail on it: an old tool must still decode a journal
  written by newer firmware.

### Settings problem (type 14)

Written right after Boot when the stored settings could not be used as they are and defaults were taken instead.
`arg8` is a bit set: 1 = a stored value failed its length, CRC or range check (only that value is reset), 2 = the
stored data has another schema version (every xbike value ignored), 4 = settings could not be mounted (the bridge
runs without persistence). `arg16` = 0. A normal boot writes no such record.

### Crash fingerprint (types 15, 16, 17)

When the previous boot ended in a fatal error and left a fingerprint (program counter, link register, Zephyr
`K_ERR_*` reason), the boot writes three consecutive records right after Boot (and WatchdogReset, if any). The
72 bits do not fit one record (24 payload bits each), so:

| Order | Type | arg8 | arg16 |
|---|---|---|---|
| 1 | 15 CrashPc | pc bits 16-23 | pc bits 0-15 |
| 2 | 16 CrashLr | lr bits 16-23 | lr bits 0-15 |
| 3 | 17 CrashFaultHigh | reason (saturates at 255) | pc bits 24-31 in the low byte, lr bits 24-31 in the high byte |

Decode: `pc = (arg16_3 & 0xFF) << 24 | arg8_1 << 16 | arg16_1`; `lr = (arg16_3 >> 8) << 24 | arg8_2 << 16 | arg16_2`;
`reason = arg8_3`. Match the three by type; if the ring overwrote part of a triple, show what is left. Look the
`pc` up in the `.map` or ELF of the exact firmware build (`arm-none-eabi-addr2line -e zephyr.elf <pc>`). The
crash-loop counter (safe mode after five quick abnormal resets) is independent of these records.

### Suppressed records (type 18)

At most 50 records per 24 hours are written to flash (wear guard); the rest stay in the RAM ring only and are
counted. When the next 24-hour window opens, the first persisted record is followed by one JournalSuppressed record:
`arg16` = how many records the previous window kept out of flash (saturates at 65535), `arg8` = 0. The counter is
then reset. This costs one extra flash record only in a window that follows a window with suppressed records. The
count of a window that ends in a reboot is lost (the window and the counter restart at every boot).

## Reading it from a Mac

`tools/hil/xbike_check` reads Device Information but not yet this service. Until it does, use a generic Bluetooth
browser, for example **LightBlue** (Mac App Store) or **nRF Connect** (iPhone):

1. Pedal so the bridge advertises (two revolutions within 10 s). It shows up as `Xbike`.
2. Connect, open the service `D74D0001-454D-4FFA-975D-351F2BCBEB86`, read each characteristic, and copy the value as
   hex.
3. Decode Status with Python on the Mac (no packages needed):

   ```
   python3 -c 'import struct,sys; b=bytes.fromhex(sys.argv[1]); v,r,_,up,lost,ovf,jd,skip,advf,sent=struct.unpack("<BBHIIIIIII",b[:32]); print(dict(layout=v,reset=r,uptime_s=up,events_lost=lost,command_overflows=ovf,journal_dropped=jd,notify_skipped=skip,adv_start_failures=advf,notify_sent=sent))' <hex>
   ```

   and the journal:

   ```
   python3 -c 'import struct,sys; b=bytes.fromhex(sys.argv[1]); print("version",b[0],"count",b[1],"dropped",b[2]); [print(struct.unpack_from("<IBBH",b,4+8*i)) for i in range(b[1])]' <hex>
   ```

## Bluetooth address

The bridge's address never changes: not after a reboot, a reflash, a settings wipe or (on the optional Apple Home
track) a Matter factory reset (architecture 5.2, edge case B7). It is a static random address computed at
every start from the chip's factory device ID (FICR DEVICEID, 8 bytes, read through Zephyr's hwinfo driver) and is
never stored:

```
h = FNV-1a-64("xbike-ble-addr-v1" + device_id)       # offset basis 0xcbf29ce484222325, prime 0x100000001b3
addr = lowest 6 bytes of h (little-endian), top two bits of the most significant byte set to 11
if the remaining 46 bits are all 0 or all 1: flip bit 0
```

The same in Python, for checking a board whose device ID you know (`device_id` as hex, byte order as hwinfo
returns it):

```
python3 -c 'import sys; h=0xcbf29ce484222325
for c in b"xbike-ble-addr-v1"+bytes.fromhex(sys.argv[1]): h=((h^c)*0x100000001b3)%2**64
a=bytearray(h.to_bytes(8,"little")[:6]); a[5]|=0xC0; print(":".join("%02X"%x for x in reversed(a)))' 0123456789abcdef
```

The implementation is `firmware/app/src/adapters/ble/ble_address.h`, tested in `firmware/app/tests/host`. Note that
macOS and iOS never show the address itself (CoreBluetooth gives a per-Mac identifier instead): a stable address
shows as the Watch reconnecting without pairing again, and as `xbike_check` reporting the same `id` before and after
a reflash on the same Mac.
