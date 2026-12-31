# Overlay triplet: Apple Silicon macOS, dynamic linkage; release-only deps when LIVIM_CI_RELEASE_ONLY is set.
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)

set(VCPKG_CMAKE_SYSTEM_NAME Darwin)
set(VCPKG_OSX_ARCHITECTURES arm64)
# Without it, dependencies require the macOS version of the machine that built them.
set(VCPKG_OSX_DEPLOYMENT_TARGET 14.0)

if(DEFINED ENV{LIVIM_CI_RELEASE_ONLY})
    set(VCPKG_BUILD_TYPE release)
endif()
