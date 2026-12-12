# libusb for Android, built from third_party/libusb (v1.0.29) as a shared library, plus a pkg-config
# file so devourer's pkg_check_modules(libusb-1.0) finds its headers. The library itself is linked
# explicitly (target_link_libraries(devourer PUBLIC usb-1.0-shared)).
set(_lu ${FPVDROID_ROOT}/third_party/libusb)
add_library(usb-1.0-shared SHARED
  ${_lu}/libusb/core.c ${_lu}/libusb/descriptor.c ${_lu}/libusb/hotplug.c ${_lu}/libusb/io.c
  ${_lu}/libusb/strerror.c ${_lu}/libusb/sync.c
  ${_lu}/libusb/os/linux_usbfs.c ${_lu}/libusb/os/linux_netlink.c
  ${_lu}/libusb/os/events_posix.c ${_lu}/libusb/os/threads_posix.c)
set_target_properties(usb-1.0-shared PROPERTIES OUTPUT_NAME "usb-1.0")
target_include_directories(usb-1.0-shared PRIVATE ${_lu}/android ${_lu}/libusb/os)
target_include_directories(usb-1.0-shared PUBLIC ${_lu}/libusb)
target_compile_options(usb-1.0-shared PRIVATE -w)
target_link_libraries(usb-1.0-shared PUBLIC log)

set(_pcdir ${CMAKE_BINARY_DIR}/pkgconfig)
file(MAKE_DIRECTORY ${_pcdir})
file(WRITE ${_pcdir}/libusb-1.0.pc
"Name: libusb-1.0\nDescription: libusb (fpvDROID, built in-tree for Android)\nVersion: 1.0.29\nLibs:\nCflags: -I${_lu}/libusb\n")
set(ENV{PKG_CONFIG_LIBDIR} ${_pcdir})
set(ENV{PKG_CONFIG_PATH} ${_pcdir})
set(ENV{PKG_CONFIG_SYSROOT_DIR} "")

# The emulator substitution test rebuilds this exact source set with one extra marker symbol.
# Normal application builds leave the option off and are byte-for-byte unaffected.
if(FPVDROID_LIBUSB_RUNTIME_TEST_MARKER)
  target_sources(usb-1.0-shared PRIVATE ${FPVDROID_ROOT}/native/tests/libusb_runtime_test_marker.c)
endif()
