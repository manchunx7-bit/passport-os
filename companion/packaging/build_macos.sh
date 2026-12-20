#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
[[ $(uname -s) == Darwin ]]
arch=$(uname -m)
dir=dist/studio-macos
python -m PyInstaller --noconfirm --clean --distpath "$dir" companion/packaging/macos.spec
cd "$dir"
app="AI Passport Studio.app"
bin="$app/Contents/MacOS/AI Passport Studio"
lipo -verify_arch "$arch" "$bin"
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
"$bin" --headless-check
"$bin" --esptool version
python - "$bin" <<'PY'
import subprocess, sys
subprocess.run([sys.argv[1], "--mac-window-check"], timeout=60, check=True)
PY
archive="AI-Passport-Studio-macOS-$arch.zip"
ditto -c -k --keepParent "$app" "$archive"
shasum -a 256 "$archive" > "$archive.sha256"
