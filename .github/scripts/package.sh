#!/usr/bin/env bash
# Builds both ABIs and packs the flashable ZIP into build/. Run from the repository root.
# Needs ANDROID_NDK, and cmake, ninja, curl and zip on the PATH.
set -euo pipefail

: "${ANDROID_NDK:?Set ANDROID_NDK to the NDK folder}"

JQ_URL=https://github.com/jqlang/jq/releases/download/jq-1.8.2
version=$(sed -n 's/^version=//p' module.prop)
zip_name="GameUnlocker_$version.zip"
module=build/module

rm -rf "$module" "build/$zip_name"
mkdir -p "$module/zygisk"

# add_abi <abi> <suffix used by customize.sh> <jq build> <jq sha256>
add_abi() {
  local abi=$1 suffix=$2 jq_arch=$3 jq_sum=$4 out=build/$1
  cmake -G Ninja -S cpp -B "$out" \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-31 -DCMAKE_BUILD_TYPE=Release
  cmake --build "$out"
  cp "$out/libgameunlocker.so" "$module/zygisk/$abi.so"
  cp "$out/gu_controller" "$module/gu_controller_$suffix"

  curl -fsSL --retry 3 -o "$module/jq_$suffix" "$JQ_URL/jq-linux-$jq_arch"
  echo "$jq_sum  $module/jq_$suffix" | sha256sum -c -
}

add_abi arm64-v8a arm64 arm64 8b85c817833814ddca00a144c33705546355afccf0cf39b188f3cdb48b852309
add_abi armeabi-v7a armv7 armhf 78458244fb546469b4042e9e07cf78714ef6848895eb9515df76b4eb0b1dc992

readelf=$(echo "$ANDROID_NDK"/toolchains/llvm/prebuilt/*/bin/llvm-readelf*)
for library in "$module"/zygisk/*.so; do
  [[ $("$readelf" --dyn-syms "$library") == *" zygisk_module_entry"* ]] ||
    { echo "::error::$library has no Zygisk entry point"; exit 1; }
done
# Phones with 16 KB pages refuse to load anything with smaller segments.
for binary in "$module/zygisk/arm64-v8a.so" "$module/gu_controller_arm64"; do
  "$readelf" -lW "$binary" | awk '$1 == "LOAD" && $NF != "0x4000" { bad = 1 } END { exit bad }' ||
    { echo "::error::$binary is not aligned for 16 KB pages"; exit 1; }
done

cp -R META-INF common webroot "$module/"
cp customize.sh uninstall.sh module.prop release.json README.md LICENSE THIRD_PARTY_NOTICES.md "$module/"
chmod +x "$module"/gu_controller_* "$module"/jq_*

(cd "$module" && zip -qr9X "../$zip_name" .)
(cd build && sha256sum "$zip_name" | tee "$zip_name.sha256")
