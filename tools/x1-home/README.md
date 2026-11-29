# X1: how does Apple Home present a "resistance level 1-16"?

A virtual Matter device (matter.js 0.18.1) named "Bike" in three variants. Nothing here is firmware;
it only shows how Home, the Watch and Siri treat a 1-16 value carried by a standard device type.

| Type | Device | Carries the level as |
|------|--------|----------------------|
| `light` | Dimmable Light (OnOff + LevelControl) | CurrentLevel 1..254, percent = round(v*100/254) |
| `fan` | Fan (FanControl, MultiSpeed, SpeedMax = 16) | PercentSetting 0..100 and SpeedSetting 0..16 |
| `thermostat` | Thermostat, heating only | Setpoint 1..16 degC (limits 100..1600, 0.01 degC); local temperature mirrors the setpoint |

## Run (on the Mac, same LAN as the iPhone)

```sh
cd tools/x1-home
npm ci                      # creates only a local node_modules folder; uses the already-installed Node
npm start -- --type light   # or: --type fan | --type thermostat
```

Options: `--port 5540`, `--name Bike`, `--off-policy keep|report-on` (light only, default `report-on`:
one second after a controller turns the light Off the device sets OnOff back to On).
Run one variant at a time (they share port 5540 unless you pass `--port`). Each type has its own
passcode, discriminator and storage (`.storage/<type>/`), so you can pair them one after another.
Stop with Ctrl+C.

On start it prints the manual pairing code, the QR payload, an ASCII QR code and a QR URL.
Every change written by a controller is echoed and appended to `logs/<type>-<UTC timestamp>.csv`
as `iso_time,cluster,attribute,raw_value,decoded_level`.

## Pair in Apple Home

1. Home app, "+", Add Accessory, scan the QR code (open the QR URL in a browser), or choose
   More options and enter the manual code.
2. Home warns about an "uncertified accessory" (test vendor ID 0xFFF1). That is expected: Add Anyway.
3. Name it "Bike". Pick a room.

## Remove it afterwards

Home app: long-press the tile, Settings, Remove Accessory. Then stop the process and delete
`tools/x1-home/.storage/<type>/` so the next start is fresh (otherwise it keeps its old fabric).

## Observation checklist

Fill in one column per type.

| Observation | light | fan | thermostat |
|-------------|-------|-----|------------|
| Tile look on iPhone (icon, label, what the number/percent shows) | | | |
| Control granularity: does the slider / crown move in 1 % steps? How many distinct steps in the fan? | | | |
| What the Watch Home app shows | | | |
| Siri reply to "set Bike to 12" | | | |
| Siri reply to "set Bike to 12 percent" | | | |
| Siri reply to "set the Bike to level 12" | | | |
| Raw values logged for 1 % .. 16 % (check light: percent = round(raw*100/254), raw = ceil(n*2.54)) | | | |
| Behaviour after Off (light: with `report-on` and with `keep`) | | | |
| Anything odd (rounding, values jumping, accessory "No Response") | | | |
