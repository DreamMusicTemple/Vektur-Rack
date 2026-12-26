#!/bin/bash
# Builds an unsigned release archive. Signing happens later, when it is sent to TestFlight.
# Usage: apple/archive.sh <output.xcarchive> [build number]
set -eo pipefail
cd "$(dirname "$0")"
sdk=$(xcrun --sdk iphoneos --show-sdk-version)
if [ "${sdk%%.*}" -lt 26 ]; then echo "error: App Store Connect needs the iOS 26 SDK or later; this Mac has $sdk"; exit 1; fi
xcodegen
xcodebuild -project VekturRack.xcodeproj -scheme VekturRack -configuration Release -destination 'generic/platform=iOS' \
  -archivePath "$1" CURRENT_PROJECT_VERSION="${2:-1}" CODE_SIGNING_ALLOWED=NO archive
app="$1/Products/Applications/VekturRack.app"
get() { /usr/libexec/PlistBuddy -c "Print :$2" "$1/Info.plist"; }
au="$app/PlugIns/VekturSynthAU.appex"
echo "App $(get "$app" CFBundleIdentifier) $(get "$app" CFBundleShortVersionString) ($(get "$app" CFBundleVersion)), SDK $sdk"
# The mistakes that make Apple refuse an upload
[ "$(get "$app" CFBundleVersion)" = "$(get "$au" CFBundleVersion)" ] || { echo "error: app and plug-in build numbers differ"; exit 1; }
[ "$(get "$app" CFBundleShortVersionString)" = "$(get "$au" CFBundleShortVersionString)" ] || { echo "error: app and plug-in versions differ"; exit 1; }
[[ "$(get "$au" CFBundleIdentifier)" == "$(get "$app" CFBundleIdentifier)".* ]] || { echo "error: plug-in identifier must start with the app's"; exit 1; }
get "$app" CFBundleIcons:CFBundlePrimaryIcon:CFBundleIconName > /dev/null || { echo "error: no app icon"; exit 1; }
[ -f "$app/PrivacyInfo.xcprivacy" ] || { echo "error: no privacy manifest"; exit 1; }
[ "$(ls "$1/Products")" = "Applications" ] || { echo "error: the archive holds more than the app"; exit 1; }
