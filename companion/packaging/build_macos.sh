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
lipo "$bin" -verify_arch "$arch"
if grep -rlE '/(usr/local|opt/homebrew)/Cellar/' "$app/Contents/Frameworks"; then
  echo "Homebrew libraries only run on the build machine's macOS version or newer" >&2
  exit 1
fi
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
