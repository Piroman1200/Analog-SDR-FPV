#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

: "${ANDROID_HOME:?Nix shell must provide ANDROID_HOME}"
: "${ANDROID_NDK_ROOT:?Nix shell must provide ANDROID_NDK_ROOT}"

# Build both the app and its instrumentation APK for the x86_64 emulator ABI.
(
  cd android
  gradle --no-daemon -Pabi=x86_64 -PlibusbRuntimeTest=true assembleDebug assembleDebugAndroidTest
)

# Rebuild the pinned libusb 1.0.29 Android sources with one extra exported marker symbol.
# The replacement remains ABI-compatible with the app's normal libusb dependency.
cmake -S native/tests/libusb-substitution -B build/libusb-substitution \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=x86_64 \
  -DANDROID_PLATFORM=android-29 \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build/libusb-substitution --parallel 2 --target usb-1.0-shared

APK="android/app/build/outputs/apk/debug/app-debug.apk"
TEST_APK="android/app/build/outputs/apk/androidTest/debug/app-debug-androidTest.apk"
REPLACEMENT="build/libusb-substitution/libusb-1.0.so"
test -f "$APK"
test -f "$TEST_APK"
test -f "$REPLACEMENT"

OUT="dist/libusb-runtime-substitution"
TMP="$(mktemp -d)"
mkdir -p "$OUT"
unzip -q "$APK" -d "$TMP/apk"
test -f "$TMP/apk/lib/x86_64/libusb-1.0.so"
test -f "$TMP/apk/lib/x86_64/libfpvdroid.so"
cp "$REPLACEMENT" "$TMP/apk/lib/x86_64/libusb-1.0.so"
# Update only the replacement .so and store it uncompressed, preserving all other APK entries.
cp "$APK" "$OUT/app-debug-substituted-unaligned.apk"
(
  cd "$TMP/apk"
  zip -0 -u "$ROOT/$OUT/app-debug-substituted-unaligned.apk" lib/x86_64/libusb-1.0.so
)
# Align every uncompressed native library for 16 KB Android page-size devices.
"$ANDROID_HOME/build-tools/35.0.1/zipalign" -P 16 -f 4 \
  "$OUT/app-debug-substituted-unaligned.apk" "$OUT/app-debug-substituted-aligned.apk"
KEYSTORE="$TMP/runtime-test.keystore"
keytool -genkeypair -noprompt \
  -keystore "$KEYSTORE" -storepass android -keypass android -alias androiddebugkey \
  -dname "CN=Android Debug,O=Android,C=US" -keyalg RSA -keysize 2048 -validity 10000
"$ANDROID_HOME/build-tools/35.0.1/apksigner" sign \
  --ks "$KEYSTORE" --ks-key-alias androiddebugkey --ks-pass pass:android --key-pass pass:android \
  --out "$OUT/app-debug-substituted.apk" "$OUT/app-debug-substituted-aligned.apk"
"$ANDROID_HOME/build-tools/35.0.1/apksigner" sign \
  --ks "$KEYSTORE" --ks-key-alias androiddebugkey --ks-pass pass:android --key-pass pass:android \
  --out "$OUT/app-debug-androidTest.apk" "$TEST_APK"
"$ANDROID_HOME/build-tools/35.0.1/apksigner" verify "$OUT/app-debug-substituted.apk"
"$ANDROID_HOME/build-tools/35.0.1/apksigner" verify "$OUT/app-debug-androidTest.apk"
echo "Built substituted APK with source-built libusb marker: $OUT/app-debug-substituted.apk"
