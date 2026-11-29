#!/bin/zsh
# Builds the Bluetooth side of the bench as a small .app bundle (macOS kills a process that uses Bluetooth
# without an app bundle that has NSBluetoothAlwaysUsageDescription). Result: tools/hil/build/XbikeCheck.app
# run.py starts it for you. By hand: open -W -n --stdout out.log --stderr out.log build/XbikeCheck.app --args --help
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
<key>NSBluetoothAlwaysUsageDescription</key><string>$2 listens to the Xbike bridge over Bluetooth during bench tests.</string>
</dict></plist>
PLIST
  codesign -s - --force "$app" 2>/dev/null
  echo "built $app"
}
build xbike_check.swift XbikeCheck
