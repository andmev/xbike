# Security policy

## Supported versions

Until the first stable release only the latest commit on `develop` is supported. After that, the latest
release.

## Reporting a vulnerability

Please do **not** open a public issue. Use GitHub's private reporting:
[Report a vulnerability](https://github.com/andmev/xbike/security/advisories/new).

Include what you found, how to reproduce it, and the firmware version or commit. You should get an answer
within a week. This is a hobby project maintained in spare time; fixes are best effort.

## What is in scope

- The firmware: Bluetooth services, Matter commissioning, flash layout and bootloader protection
- The tooling in `tools/` and the CI workflows

## Known, accepted properties

- The Bluetooth cycling services are unencrypted and unbonded by design, as most cycling sensors are: anyone in
  radio range can read cadence and power while you ride.
- The device uses a fixed Bluetooth address so that the Watch can find it again.
- Development builds use the Matter test vendor ID and test certificates. They are for personal use only.
