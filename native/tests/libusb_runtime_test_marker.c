// Test-only marker compiled into the replacement libusb shared object used by the Android emulator CI.
// This extra symbol proves the installed APK loaded the substituted library, not the original packaged copy.
__attribute__((visibility("default")))
int fpvdroid_libusb_runtime_test_marker(void) {
  return 0x4c555342;
}
