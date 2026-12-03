# Minimal iOS device toolchain for New C-Core Unreal builds.
# Mirrors the old c-core ios.toolchain.cmake used by BuildCCoreLibs.sh.
#
# Targets iphoneos (device). Do not add x86_64 here — that arch is only valid
# with the iphonesimulator SDK and fails with "architecture not supported".
set(CMAKE_SYSTEM_NAME iOS)
set(CMAKE_OSX_ARCHITECTURES "arm64")
set(CMAKE_XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH NO)

# Set minimum iOS deployment target.
# 13.0 required: New C-Core stdlib provider calls aligned_alloc.
set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0")

# Pair the iPhoneOS SDK with the Xcode toolchain that shipped it.
# /usr/bin/clang follows xcode-select and can resolve to Command Line Tools,
# whose linker rejects current iPhoneOS TBD stubs (arm64e.x1-ios).
execute_process(
  COMMAND xcode-select -print-path
  OUTPUT_VARIABLE _PN_DEVELOPER_DIR
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET
)
set(_PN_XCODE_BIN "${_PN_DEVELOPER_DIR}/Toolchains/XcodeDefault.xctoolchain/usr/bin")
set(_PN_IOS_SDK "${_PN_DEVELOPER_DIR}/Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk")

if(EXISTS "${_PN_IOS_SDK}")
  set(CMAKE_OSX_SYSROOT "${_PN_IOS_SDK}")
else()
  set(CMAKE_OSX_SYSROOT iphoneos)
endif()

if(EXISTS "${_PN_XCODE_BIN}/clang")
  set(CMAKE_C_COMPILER "${_PN_XCODE_BIN}/clang")
  set(CMAKE_CXX_COMPILER "${_PN_XCODE_BIN}/clang++")
else()
  set(CMAKE_C_COMPILER /usr/bin/clang)
  set(CMAKE_CXX_COMPILER /usr/bin/clang++)
endif()
