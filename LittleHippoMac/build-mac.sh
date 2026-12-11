#!/bin/sh
set -eu

source_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
workspace=$(dirname -- "$source_dir")
output=${1:-"$workspace/Pets/Little-Hippo/macos-apple-silicon"}
app="$output/Little Hippo.app"
version=11.0

mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp "$source_dir/Info.plist" "$app/Contents/Info.plist"
python3 "$source_dir/pack_assets.py" --output "$app/Contents/Resources"

xcrun --sdk macosx clang++ -O2 -std=c++20 -fobjc-arc \
  -fno-exceptions -fno-objc-exceptions -fno-rtti -Wall -Wextra \
  -arch arm64 "-mmacosx-version-min=$version" \
  "$source_dir/main.mm" "$workspace/LittleHippoNative/input.cpp" \
  -framework AppKit -framework Foundation \
  -o "$app/Contents/MacOS/LittleHippoMac"

codesign --force --sign - --timestamp=none "$app"
codesign --verify --deep --strict "$app"
xcrun lipo -archs "$app/Contents/MacOS/LittleHippoMac"
ditto -c -k --keepParent "$app" "$output/LittleHippo-Mac-AppleSilicon.zip"
