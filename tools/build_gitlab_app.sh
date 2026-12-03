#!/usr/bin/env bash
# Build the macOS app with a GitLab token compiled in, for the device's
# GitLab page. Asks for the instance URL and a personal access token
# (read_api), checks them, builds Clawdmeter.app, then rebuilds without the
# token so only the app bundle carries it. Nothing is written to a config
# file; the token lives in this shell's memory and the cargo process's
# environment for the build.
#
#   tools/build_gitlab_app.sh [out-dir]    (default: desktop/target/gitlab-app)
#
# Anyone with the bundle can read the token from it: don't share the build.
set -euo pipefail

repo=$(cd "$(dirname "$0")/.." && pwd)
desktop="$repo/desktop"
out=${1:-"$desktop/target/gitlab-app"}
installed=/Applications/Clawdmeter.app

[ "$(uname)" = Darwin ] || { echo "macOS only" >&2; exit 1; }

read -rp "GitLab URL [https://gitlab.com]: " url
url=${url:-https://gitlab.com}
url=${url%/}
read -rsp "GitLab personal access token (read_api): " token
echo
[ -n "$token" ] || { echo "no token given" >&2; exit 1; }

# The header goes through stdin, so the token never shows up in `ps`.
if ! user=$(printf 'PRIVATE-TOKEN: %s\n' "$token" |
  curl -fsS --max-time 20 -H @- "$url/api/v4/user" |
  sed -n 's/.*"username":"\([^"]*\)".*/\1/p'); then
  echo "GitLab rejected the token or $url is unreachable" >&2
  exit 1
fi
echo "Token OK: $user on $url"

features=()
if ! xcrun -sdk macosx metal --version >/dev/null 2>&1; then
  echo "No Metal toolchain: compiling gpui's shaders at runtime instead"
  features=(--features gpui/runtime_shaders)
fi

# Without a release version the app reports 0.1.0 and keeps offering an update.
version=
if [ -f "$installed/Contents/Info.plist" ]; then
  version=$(defaults read "$installed/Contents/Info.plist" CFBundleShortVersionString 2>/dev/null || true)
fi

build() {
  (cd "$desktop" && CLAWDMETER_VERSION="$version" cargo build --release --locked -p clawdmeter-app ${features[@]+"${features[@]}"})
}

echo "Building with the token..."
CLAWDMETER_GITLAB_URL="$url" CLAWDMETER_GITLAB_TOKEN="$token" build

app="$out/Clawdmeter.app"
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp "$desktop/target/release/clawdmeter" "$app/Contents/MacOS/clawdmeter"
cp "$repo/tools/packaging/icons/clawdmeter.icns" "$app/Contents/Resources/"
plist_version=${version:-0.1.0}
# Same Info.plist as release.yml: CoreBluetooth needs the usage description.
cat > "$app/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIconFile</key><string>clawdmeter</string>
  <key>CFBundleIdentifier</key><string>com.clawdmeter.app</string>
  <key>CFBundleName</key><string>Clawdmeter</string>
  <key>CFBundleExecutable</key><string>clawdmeter</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$plist_version</string>
  <key>CFBundleVersion</key><string>$plist_version</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>LSUIElement</key><true/>
  <key>NSBluetoothAlwaysUsageDescription</key><string>Clawdmeter sends your Claude Code usage to your Clawdmeter over Bluetooth.</string>
</dict></plist>
EOF
plutil -lint -s "$app/Contents/Info.plist"
codesign --force --sign - "$app"

echo "Rebuilding without the token, so the build folder doesn't keep it..."
build
if leftovers=$(grep -rlF -- "$token" "$desktop/target/release" 2>/dev/null) && [ -n "$leftovers" ]; then
  echo "These build files still contain the token; deleting them:" >&2
  echo "$leftovers" >&2
  echo "$leftovers" | while IFS= read -r f; do rm -f -- "$f"; done
fi
unset token

echo "Built $app"
read -rp "Install it to $installed (quits a running Clawdmeter)? [y/N] " answer
if [[ $answer =~ ^[Yy] ]]; then
  ditto "$app" "$installed.new"
  pkill -x clawdmeter || true
  rm -rf "$installed"
  mv "$installed.new" "$installed"
  rm -rf "$app"
  open "$installed"
  echo "Installed and started $installed"
else
  echo "Not installed. The bundle in $out carries the token: delete it when done."
fi
