#!/bin/zsh
# Builds the Mac Bluetooth tools as small .app bundles (macOS needs an app bundle
# with NSBluetoothAlwaysUsageDescription, otherwise the process is killed on first BLE use).
# Run them with: open -W -n --stdout out.log --stderr out.log build/<Name>.app [--args ...]
set -euo pipefail
cd "${0:A:h}"
mkdir -p build
build() { # $1 source, $2 app name
  local app="build/$2.app"
  rm -rf "$app"; mkdir -p "$app/Contents/MacOS"
  swiftc -O "$1" -o "$app/Contents/MacOS/$2"
  cat > "$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>local.xbike.$2</string>
<key>CFBundleName</key><string>$2</string>
<key>CFBundleExecutable</key><string>$2</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>LSUIElement</key><true/>
<key>NSBluetoothAlwaysUsageDescription</key><string>$2 talks to the Xbike Max and Apple Watch over Bluetooth.</string>
</dict></plist>
PLIST
  codesign -s - --force "$app" 2>/dev/null
  echo "built $app"
}
build xbike_probe.swift  XbikeProbe    # scan, connect, dump every characteristic for N seconds
build xbike_logger.swift XbikeLogger   # guided 14-phase session (Ukrainian voice), logs all channels
build xbike_bridge.swift XbikeBridge   # Mac test bridge: bike FTMS cadence -> CSC sensor for Apple Watch
