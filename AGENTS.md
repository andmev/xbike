# Rules for AI coding agents (and a fast orientation for humans)

Read [CONTRIBUTING.md](CONTRIBUTING.md) first; this file adds what an automated agent most often gets wrong.

- **Install nothing on the host.** All builds and tests run through `firmware/scripts/dev.sh` (container).
  The SDK volume can be mounted by one container at a time; parallel work uses `--no-ncs` or its own volume
  (`XBIKE_FW_VOLUME=<name>`).
- **Targeted tests while working, full suites in CI.** Commands: [`.claude/rules/testing.md`](.claude/rules/testing.md).
- **Do not change** the flash layout, `tools/fw/check_uf2.py` limits, or the SDK pin in `firmware/west.yml`.
- **`firmware/core` never includes Zephyr headers** and never reads a clock; write the failing test first.
- **The architecture document is the authority** ([`docs/firmware-architecture.md`](docs/firmware-architecture.md)).
  If code and document disagree, say so; do not silently pick one. Mark judgment calls with `// DECISION:`.
- **State what was not verified.** No board attached means "builds and passes simulator tests", not "works".
- Nordic's SDK v3.4.2 is newer than most training data: read the SDK sources in the container instead of
  guessing API names.
