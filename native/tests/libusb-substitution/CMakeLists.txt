cmake_minimum_required(VERSION 3.22)
project(fpvdroid_libusb_runtime_substitution C)

# Build the exact pinned libusb Android sources as a standalone replacement shared object.
get_filename_component(FPVDROID_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(FPVDROID_LIBUSB_RUNTIME_TEST_MARKER ON CACHE BOOL "" FORCE)
include("${FPVDROID_ROOT}/native/cmake/libusb_android.cmake")
