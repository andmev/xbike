# Releasing

## Versions

Semantic Versioning, `vMAJOR.MINOR.PATCH`:

- **MAJOR** — a change that forces users to do something: re-pair the Watch, set the level again, or a new
  flash layout (which should never happen).
- **MINOR** — new behavior that keeps existing pairings and settings.
- **PATCH** — fixes only.

Pre-releases use a suffix: `v0.3.0-rc.1`. Everything below `v1.0.0` is experimental: expect rough edges.

The firmware reports its version in the Bluetooth Device Information service and in the diagnostics
characteristic. The version comes from the git tag at build time.

## Branches

- `develop` — default branch; all pull requests go here; CI must be green.
- `main` — moves only when a release is cut; always equals the latest release tag.

## What a release contains

The release workflow ([`.github/workflows/release.yml`](../.github/workflows/release.yml)) runs on a pushed
tag `v*` and attaches to the GitHub release:

| File | What |
|---|---|
| `xbike-<version>-ble_only.uf2` | the product firmware: cadence and power for the Watch, display and buttons |
| `SHA256SUMS` | Checksums of the files above |

Every UF2 has passed `tools/fw/check_uf2.py`: it cannot touch the bootloader.

## Cutting a release (maintainer)

1. CI on `develop` is green; the hardware checklist below is done on a real board (or the open items are named in
   the changelog).
2. Move the "Unreleased" notes in `CHANGELOG.md` under a new heading `## [x.y.z] - YYYY-MM-DD`, and add the
   compare and tag links at the bottom.
3. Merge `develop` into `main` (fast-forward).
4. Tag and push: `git tag -a vX.Y.Z -m "vX.Y.Z" && git push origin vX.Y.Z`.
5. The workflow builds, checks and publishes the release with the changelog section as notes. Tags with a
   suffix (`-rc.1`, `-alpha.1`) are published as pre-releases.

## Release notes

The notes of a release are the matching section of [`CHANGELOG.md`](../CHANGELOG.md). The workflow extracts the
section whose heading matches `## [x.y.z]` exactly, so keep that format. Write the section before tagging.

## Hardware checklist before a release

- [ ] The UF2 flashes by drag and drop, and a double press of RESET still enters the bootloader afterwards; the
      10 s two-button gesture also enters it
- [ ] Cadence and power appear on an Apple Watch in an Indoor Cycle workout; a 12-minute pause is survived
- [ ] The level and the settings survive the update; the display and both buttons work
- [ ] Battery (needs a fitted cell): the reading matches a multimeter within 0.05 V; LOW BATTERY and the power-off
      below 3.30 V were exercised at least once on this hardware revision
- [ ] Sleep current (needs a fitted cell): measured on the release build after the last firmware change, display
      asleep, Bluetooth idle (target: 30 uA or less)

### Results for v1.0.0 (2026-12-02)

Perfboard prototype with the XIAO soldered directly and a 1500 mAh LiPo; the release image on USB (rc.1) and the
`batdemo` variant for the low-battery path.

- [x] Runs from the battery without USB.
- [x] Charging confirmed (`charging 1`) with the 100 mA build.
- [x] Display, both buttons, reed, grips, Watch cadence and power checked.
- [x] LOW BATTERY shown on hardware with the `batdemo` variant.
- [ ] Battery reading compared with a multimeter (within 0.05 V): not verified. The battery pads were closed in
      before a reading taken at the same moment as the device's; one pair taken at different moments while charging
      (meter 3.92 V, device 3.828 V) does not count. Known gap; check on the next build before closing the board.
- [ ] Sleep current: **not measured** (no microamp meter; open question Q4, default no). Known gap, stated under
      "Known limitations" in the 1.0.0 changelog section. The first release after a measurement ticks it.

## Installing a release (users)

1. Download the `.uf2` and `SHA256SUMS`; check with `shasum -a 256 -c SHA256SUMS`.
2. Connect the board over USB and press RESET twice quickly. A drive named `XIAO-SENSE` (or similar) appears.
3. Copy the `.uf2` onto the drive. The board restarts by itself. On a Mac, copy with `cp -X file.uf2 /Volumes/XIAO-SENSE/`
   (or `firmware/scripts/flash.sh`): a plain `cp` can stop half-way with `fcopyfile failed`, and the board then
   does not start. If that happens, press RESET twice and copy again.
