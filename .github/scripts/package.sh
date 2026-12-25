#!/usr/bin/env bash
# Builds every ABI and packs the flashable ZIP into build/. Run from the repository root.
# Needs ANDROID_NDK, and cmake, ninja, curl and zip on the PATH.
set -euo pipefail

: "${ANDROID_NDK:?Set ANDROID_NDK to the NDK folder}"

JQ_URL=https://github.com/jqlang/jq/releases/download/jq-1.8.2
version=$(sed -n 's/^version=//p' module.prop)
zip_name="GameUnlocker_$version.zip"
module=build/module

rm -rf "$module" "build/$zip_name"
mkdir -p "$module/zygisk"

# add_library <abi>
add_library() {
  cmake -G Ninja -S cpp -B "build/$1" \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$1" -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=Release
  cmake --build "build/$1"
  cp "build/$1/libgameunlocker.so" "$module/zygisk/$1.so"
}

# add_tools <abi> <the root managers' name for it> <jq build> <jq sha256>
add_tools() {
  cp "build/$1/gu_controller" "$module/gu_controller_$2"
  curl -fsSL --retry 3 -o "$module/jq_$2" "$JQ_URL/jq-linux-$3"
  echo "$4  $module/jq_$2" | sha256sum -c -
}

# PC emulators are x86_64 and start 32-bit games as x86.
for abi in arm64-v8a armeabi-v7a x86_64 x86; do add_library "$abi"; done
add_tools arm64-v8a arm64 arm64 8b85c817833814ddca00a144c33705546355afccf0cf39b188f3cdb48b852309
add_tools armeabi-v7a arm armhf 78458244fb546469b4042e9e07cf78714ef6848895eb9515df76b4eb0b1dc992
add_tools x86_64 x64 amd64 b1c22172dd303f3be49e935aa56aa48a8b7a46e0bc838b4997d3bb451495870f

readelf=$(echo "$ANDROID_NDK"/toolchains/llvm/prebuilt/*/bin/llvm-readelf*)
for library in "$module"/zygisk/*.so; do
  [[ $("$readelf" --dyn-syms "$library") == *" zygisk_module_entry"* ]] ||
    { echo "::error::$library has no Zygisk entry point"; exit 1; }
done
# Phones with 16 KB pages refuse to load anything with smaller segments.
for binary in "$module"/zygisk/*64*.so "$module"/gu_controller_*64; do
  "$readelf" -lW "$binary" | awk '$1 == "LOAD" && $NF != "0x4000" { bad = 1 } END { exit bad }' ||
    { echo "::error::$binary is not aligned for 16 KB pages"; exit 1; }
done

cp -R META-INF common webroot "$module/"
cp customize.sh uninstall.sh module.prop release.json README.md LICENSE THIRD_PARTY_NOTICES.md "$module/"
chmod +x "$module"/gu_controller_* "$module"/jq_*

(cd "$module" && zip -qr9X "../$zip_name" .)
(cd build && sha256sum "$zip_name" | tee "$zip_name.sha256")
