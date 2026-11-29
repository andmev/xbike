# Releasing

## Versions

Semantic Versioning, `vMAJOR.MINOR.PATCH`:

- **MAJOR** — a change that forces users to do something: re-pair in Apple Home, re-pair the Watch, or a new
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
| `xbike-<version>-ble_only.uf2` | "Bluetooth only" firmware: cadence on the Watch |
| `xbike-<version>-full.uf2` | Full firmware with Matter (from the stage where it exists) |
| `SHA256SUMS` | Checksums of the files above |

Every UF2 has passed `tools/fw/check_uf2.py`: it cannot touch the bootloader.

## Cutting a release (maintainer)

1. CI on `develop` is green; the hardware checklist below is done on a real board.
2. Move the "Unreleased" notes in `CHANGELOG.md` under a new heading `## [x.y.z] - YYYY-MM-DD`.
3. Merge `develop` into `main` (fast-forward).
4. Tag and push: `git tag -a vX.Y.Z -m "vX.Y.Z" && git push origin vX.Y.Z`.
5. The workflow builds, checks and publishes the release with the changelog section as notes. Tags with a
   suffix (`-rc.1`, `-alpha.1`) are published as pre-releases.

## Hardware checklist before a release

- [ ] The UF2 flashes by drag and drop, and a double press of RESET still enters the bootloader afterwards
- [ ] Cadence appears on an Apple Watch in an Indoor Cycle workout; a 12-minute pause is survived
- [ ] Battery level is shown; the low-battery path was exercised at least once on this hardware revision
- [ ] Sleep current measured after the last firmware change (target: 30 µA or less when idle)
- [ ] From the Matter stage on: pairing in Apple Home survives the update; the level persists

## Installing a release (users)

1. Download the `.uf2` and `SHA256SUMS`; check with `shasum -a 256 -c SHA256SUMS`.
2. Connect the board over USB and press RESET twice quickly. A drive named `XIAO-SENSE` (or similar) appears.
3. Copy the `.uf2` onto the drive. The board restarts by itself.
