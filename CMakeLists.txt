cmake_minimum_required(VERSION 3.25)

# Must be set before project(); >= Qt's minimum (Qt 6.11 -> macOS 12).
if (NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS deployment version")
endif()

project(LiViM VERSION 0.1.0 LANGUAGES CXX)

if (APPLE)
    enable_language(OBJCXX)   # camera backend is Objective-C++
endif()

if (WIN32)
    enable_language(RC)       # .exe icon resource
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(OpenCV CONFIG REQUIRED COMPONENTS core imgproc videoio)
find_package(Dawn CONFIG REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets)
if (UNIX AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS WaylandClient)
endif()

qt_standard_project_setup()

# Strict warnings for our own code only; dependency headers arrive via -isystem.
add_library(livim_warnings INTERFACE)
if (MSVC)
    target_compile_options(livim_warnings INTERFACE /W4 /permissive-)
else()
    target_compile_options(livim_warnings INTERFACE -Wall -Wextra -Wpedantic -Wconversion -Wno-sign-conversion)
endif()
option(LIVIM_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
if (LIVIM_WARNINGS_AS_ERRORS)
    target_compile_options(livim_warnings INTERFACE $<IF:$<BOOL:${MSVC}>,/WX,-Werror>)
endif()

# The WGSL shaders are compiled into the binary as string literals.
set(LIVIM_WGSL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/processing/wgpu/shaders")
file(GLOB LIVIM_WGSL_SOURCES CONFIGURE_DEPENDS "${LIVIM_WGSL_DIR}/*.wgsl")
set(LIVIM_WGSL_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/wgsl_embedded.hpp")
add_custom_command(OUTPUT "${LIVIM_WGSL_HEADER}"
    COMMAND ${CMAKE_COMMAND} -DSHADER_DIR=${LIVIM_WGSL_DIR} -DOUTPUT=${LIVIM_WGSL_HEADER}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedWgsl.cmake"
    DEPENDS ${LIVIM_WGSL_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedWgsl.cmake"
    COMMENT "Embedding WGSL shaders")
add_custom_target(livim_wgsl_gen DEPENDS "${LIVIM_WGSL_HEADER}")

qt_add_executable(livim WIN32 MACOSX_BUNDLE
    src/app/main.cpp
    src/app/HeadlessExport.hpp
    src/app/HeadlessExport.cpp
    src/core/Clock.hpp
    src/core/Frame.hpp
    src/core/BoundedQueue.hpp
    src/core/LatestFrameMailbox.hpp
    src/core/AtomicConfig.hpp
    src/core/AtomicSharedPtr.hpp
    src/core/PipelineTypes.hpp
    src/core/FramePool.hpp
    src/core/FramePool.cpp
    src/core/Instrumentation.hpp
    src/core/Instrumentation.cpp
    src/core/GpuSupport.hpp
    src/core/GpuSupport.cpp
    src/core/Utf8Path.hpp
    src/core/IFrameSink.hpp
    src/core/IVideoRenderer.hpp
    src/source/ISource.hpp
    src/source/SourceBase.hpp
    src/source/SourceBase.cpp
    src/source/FileSource.hpp
    src/source/FileSource.cpp
    src/source/CameraSource.hpp
    src/source/CameraSource.cpp
    src/source/CameraEnumerator.hpp
    src/processing/IProcessor.hpp
    src/processing/PreprocessProcessor.hpp
    src/processing/PreprocessProcessor.cpp
    src/processing/GrayscaleProcessor.hpp
    src/processing/GrayscaleProcessor.cpp
    src/processing/MagnificationProcessor.hpp
    src/processing/MagnificationProcessor.cpp
    src/processing/MagnificationParamsUi.hpp
    src/processing/wgpu/WgpuMat.hpp
    src/processing/wgpu/WgpuContext.hpp
    src/processing/wgpu/WgpuContext.cpp
    src/processing/wgpu/WgpuOps.hpp
    src/processing/wgpu/WgpuOps.cpp
    src/processing/wgpu/WgpuMagnifyCore.hpp
    src/processing/wgpu/WgpuMagnifyCore.cpp
    src/processing/wgpu/WgpuMagnificationProcessor.hpp
    src/processing/wgpu/WgpuMagnificationProcessor.cpp
    src/processing/wgpu/WgpuUploadStage.hpp
    src/processing/wgpu/WgpuUploadStage.cpp
    src/processing/wgpu/WgpuDownloadStage.hpp
    src/processing/wgpu/WgpuDownloadStage.cpp
    src/processing/magnification/ComplexMat.hpp
    src/processing/magnification/MagnifyCore.hpp
    src/processing/magnification/SpatialFilter.hpp
    src/processing/magnification/SpatialFilter.cpp
    src/processing/magnification/TemporalFilter.hpp
    src/processing/magnification/TemporalFilter.cpp
    src/processing/magnification/RieszPyramid.hpp
    src/processing/magnification/RieszPyramid.cpp
    src/processing/ProcessingChain.hpp
    src/processing/ProcessingChain.cpp
    src/processing/ChainBuilder.hpp
    src/processing/ChainBuilder.cpp
    src/export/ExportTypes.hpp
    src/export/IExportFrameSource.hpp
    src/export/FileExportFrameSource.hpp
    src/export/FileExportFrameSource.cpp
    src/export/BufferExportFrameSource.hpp
    src/export/BufferExportFrameSource.cpp
    src/export/RecordingBuffer.hpp
    src/export/RecordingBuffer.cpp
    src/export/Exporter.hpp
    src/export/Exporter.cpp
    src/pipeline/PlaybackController.hpp
    src/pipeline/PlaybackController.cpp
    src/ui/Theme.hpp
    src/ui/Theme.cpp
    src/ui/Icons.hpp
    src/ui/Icons.cpp
    src/ui/DisplayWidget.hpp
    src/ui/DisplayWidget.cpp
    src/ui/CameraSelectDialog.hpp
    src/ui/CameraSelectDialog.cpp
    src/ui/SourceControlsView.hpp
    src/ui/SourceControlsView.cpp
    src/ui/FileControlsView.hpp
    src/ui/FileControlsView.cpp
    src/ui/CameraControlsView.hpp
    src/ui/CameraControlsView.cpp
    src/ui/TimelineView.hpp
    src/ui/TimelineView.cpp
    src/ui/ToggleSwitch.hpp
    src/ui/ToggleSwitch.cpp
    src/ui/SegmentedControl.hpp
    src/ui/SegmentedControl.cpp
    src/ui/SliderRow.hpp
    src/ui/SliderRow.cpp
    src/ui/RangeSlider.hpp
    src/ui/RangeSlider.cpp
    src/ui/MagnificationControls.hpp
    src/ui/MagnificationControls.cpp
    src/ui/ProcessingPanel.hpp
    src/ui/ProcessingPanel.cpp
    src/ui/StatusHealth.hpp
    src/ui/StatusStrip.hpp
    src/ui/StatusStrip.cpp
    src/ui/ExportSettingsDialog.hpp
    src/ui/ExportSettingsDialog.cpp
    src/ui/ExportProgressDialog.hpp
    src/ui/ExportProgressDialog.cpp
    src/ui/MainWindow.hpp
    src/ui/MainWindow.cpp
)

target_include_directories(livim PRIVATE src "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_dependencies(livim livim_wgsl_gen)

# Camera backend: exactly one platform implementation.
if (WIN32)
    set(LIVIM_CAMERA_SOURCE src/source/CameraEnumerator_Windows.cpp)
    set(LIVIM_CAMERA_LIBS mf mfplat mfuuid ole32)   # Media Foundation + COM
    target_sources(livim PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/packaging/assets/livim.rc")
elseif (APPLE)
    set(LIVIM_CAMERA_SOURCE src/source/CameraEnumerator_macOS.mm)
    set(LIVIM_CAMERA_LIBS "-framework AVFoundation" "-framework Foundation"
                          "-framework CoreMedia"    "-framework CoreVideo")
else ()
    set(LIVIM_CAMERA_SOURCE src/source/CameraEnumerator_Linux.cpp)
    set(LIVIM_CAMERA_LIBS)
endif ()
target_sources(livim PRIVATE ${LIVIM_CAMERA_SOURCE})

target_link_libraries(livim PRIVATE
    livim_warnings
    opencv_core opencv_imgproc opencv_videoio
    dawn::webgpu_dawn
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets
    ${LIVIM_CAMERA_LIBS}
)

# Dawn loads the D3D shader compilers at run time, and only from its own directory. They are not
# imports, so neither vcpkg nor GET_RUNTIME_DEPENDENCIES finds them; without them there is no GPU engine.
if (WIN32)
    find_file(LIVIM_D3DCOMPILER_DLL d3dcompiler_47.dll
        PATHS "$ENV{WindowsSdkVerBinPath}x64"
              "$ENV{WindowsSdkDir}Redist/D3D/x64"
              "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/Redist/D3D/x64"
        NO_DEFAULT_PATH)
    set(LIVIM_DAWN_RUNTIME_DLLS
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/dxcompiler.dll"
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/dxil.dll")
    if (LIVIM_D3DCOMPILER_DLL)
        list(APPEND LIVIM_DAWN_RUNTIME_DLLS "${LIVIM_D3DCOMPILER_DLL}")
    else()
        message(WARNING "d3dcompiler_47.dll not found in the Windows SDK: the GPU engine will be unavailable.")
    endif()
    add_custom_target(livim_copy_dawn_dlls
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${LIVIM_DAWN_RUNTIME_DLLS} "${CMAKE_BINARY_DIR}/$<CONFIG>/"
        COMMENT "Copying the D3D shader compilers next to the binaries")
    add_dependencies(livim livim_copy_dawn_dlls)
endif()

# macOS bundle: Info.plist carries NSCameraUsageDescription (required for camera access).
if (APPLE)
    set(_livim_icns "${CMAKE_CURRENT_SOURCE_DIR}/packaging/assets/livim.icns")
    target_sources(livim PRIVATE "${_livim_icns}")
    set_source_files_properties("${_livim_icns}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(livim PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST          "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Info.plist.in"
        MACOSX_BUNDLE_BUNDLE_NAME         "LiViM"
        MACOSX_BUNDLE_GUI_IDENTIFIER      "io.github.tschnz.livim"
        MACOSX_BUNDLE_ICON_FILE           "livim.icns"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION      "${PROJECT_VERSION}")
endif()

# Copy the Qt platform plugins next to the binary so the app runs from the build tree (vcpkg does
# not deploy Qt plugins). Packaging bundles the full runtime closure separately below.
function(livim_deploy_qt_plugin plugin_target subdir)
    if (TARGET ${plugin_target})
        add_custom_command(TARGET livim POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_livim_plugin_root}/${subdir}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_FILE:${plugin_target}>"
                    "${_livim_plugin_root}/${subdir}/"
            VERBATIM)
    endif()
endfunction()

if (APPLE)
    set(_livim_plugin_root "$<TARGET_BUNDLE_CONTENT_DIR:livim>/PlugIns")
else()
    set(_livim_plugin_root "$<TARGET_FILE_DIR:livim>")
endif()

if (WIN32)
    livim_deploy_qt_plugin(Qt6::QWindowsIntegrationPlugin platforms)
elseif (APPLE)
    livim_deploy_qt_plugin(Qt6::QCocoaIntegrationPlugin platforms)
elseif (UNIX)
    livim_deploy_qt_plugin(Qt6::QXcbIntegrationPlugin    platforms)
    livim_deploy_qt_plugin(Qt6::QXcbGlxIntegrationPlugin xcbglintegrations)
    livim_deploy_qt_plugin(Qt6::QXcbEglIntegrationPlugin xcbglintegrations)
    livim_deploy_qt_plugin(Qt6::QWaylandIntegrationPlugin         platforms)
    livim_deploy_qt_plugin(Qt6::QWaylandXdgShellIntegrationPlugin wayland-shell-integration)
    livim_deploy_qt_plugin(Qt6::QWaylandEglClientBufferPlugin     wayland-graphics-integration-client)
    livim_deploy_qt_plugin(Qt6::QWaylandBradientDecorationPlugin  wayland-decoration-client)
    livim_deploy_qt_plugin(Qt6::QXdgDesktopPortalThemePlugin      platformthemes)
endif()

# --- Tests ---------------------------------------------------------------------------------------
enable_testing()

add_library(livim_testable STATIC
    src/app/HeadlessExport.cpp
    src/core/FramePool.cpp
    src/core/GpuSupport.cpp
    src/core/Instrumentation.cpp
    src/export/BufferExportFrameSource.cpp
    src/export/Exporter.cpp
    src/export/FileExportFrameSource.cpp
    src/export/RecordingBuffer.cpp
    src/pipeline/PlaybackController.cpp
    src/processing/ChainBuilder.cpp
    src/processing/GrayscaleProcessor.cpp
    src/processing/MagnificationProcessor.cpp
    src/processing/PreprocessProcessor.cpp
    src/processing/ProcessingChain.cpp
    src/processing/magnification/RieszPyramid.cpp
    src/processing/magnification/SpatialFilter.cpp
    src/processing/magnification/TemporalFilter.cpp
    src/processing/wgpu/WgpuContext.cpp
    src/processing/wgpu/WgpuDownloadStage.cpp
    src/processing/wgpu/WgpuMagnificationProcessor.cpp
    src/processing/wgpu/WgpuMagnifyCore.cpp
    src/processing/wgpu/WgpuOps.cpp
    src/processing/wgpu/WgpuUploadStage.cpp
    src/source/CameraSource.cpp
    src/source/FileSource.cpp
    src/source/SourceBase.cpp
    ${LIVIM_CAMERA_SOURCE})
target_include_directories(livim_testable
    PUBLIC src
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(livim_testable PUBLIC
    livim_warnings opencv_core opencv_imgproc opencv_videoio dawn::webgpu_dawn
    ${LIVIM_CAMERA_LIBS})
add_dependencies(livim_testable livim_wgsl_gen)
if (WIN32)
    add_dependencies(livim_testable livim_copy_dawn_dlls)
endif()

foreach(_test
        chain_boundaries complexmat core_primitives export_formats gpu_failure gpu_probe
        magnification_equivalence magnification_gain magnification_params playback_controller
        playback_lossless
        spatial_filter status_health temporal_filter wgpu_ops)
    add_executable(test_${_test} tests/test_${_test}.cpp)
    target_link_libraries(test_${_test} PRIVATE livim_testable)
    add_test(NAME ${_test} COMMAND test_${_test})
endforeach()

# Measures throughput, so it is not a CTest.
add_executable(bench_magnification tests/bench_magnification.cpp)
target_link_libraries(bench_magnification PRIVATE livim_testable)

# --- Install & packaging (CPack) -----------------------------------------------------------------
include(GNUInstallDirs)

# Bake the final RPATH at build time so the install step performs no RPATH rewrite. Keeps the vcpkg
# lib dir (build-tree runs) plus $ORIGIN/../lib (installed layout); Debug links vcpkg's debug libs.
if (UNIX AND NOT APPLE)
    set_target_properties(livim PROPERTIES
        BUILD_WITH_INSTALL_RPATH TRUE
        INSTALL_RPATH "$<$<CONFIG:Debug>:${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/lib;>${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib;$ORIGIN/../lib")
endif()

if (WIN32)
    install(TARGETS livim RUNTIME DESTINATION .)   # flat layout: exe + DLLs at the package root
else()
    install(TARGETS livim
        BUNDLE  DESTINATION .
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

# macOS (macdeployqt) and Linux (Qt deploy runtime) bundle the full runtime closure. Windows'
# windeployqt is Qt-only and would miss the OpenCV/ffmpeg/vcpkg DLLs, so Windows deploys manually below.
if (NOT WIN32)
    qt_generate_deploy_app_script(
        TARGET livim
        OUTPUT_SCRIPT _livim_deploy_script
        NO_TRANSLATIONS
        NO_UNSUPPORTED_PLATFORM_ERROR)
    install(SCRIPT ${_livim_deploy_script})
endif()

# Qt's Linux deploy bundles only the default xcb plugin; inject the native-Wayland set + the portal
# file-dialog theme, bundle their extra Qt libs, and rewrite RPATHs so the tree stays relocatable.
if (UNIX AND NOT APPLE)
    find_program(PATCHELF_EXECUTABLE patchelf REQUIRED)
    set(_livim_qt_plugin_src "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/Qt6/plugins")
    set(_livim_vcpkg_lib     "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib")
    install(CODE "
        set(_pfx  \"\${CMAKE_INSTALL_PREFIX}\")
        set(_real \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}\")
        set(_wl platforms/libqwayland.so
                wayland-shell-integration/libxdg-shell.so
                wayland-graphics-integration-client/libqt-plugin-wayland-egl.so
                wayland-decoration-client/libbradient.so
                platformthemes/libqxdgdesktopportal.so)
        set(_plugfiles)
        foreach(p IN LISTS _wl)
            get_filename_component(_sub \"\${p}\" DIRECTORY)
            get_filename_component(_fn  \"\${p}\" NAME)
            file(INSTALL \"${_livim_qt_plugin_src}/\${p}\" DESTINATION \"\${_pfx}/Qt6/plugins/\${_sub}\")
            execute_process(COMMAND \"${PATCHELF_EXECUTABLE}\" --set-rpath \"\\\$ORIGIN/../../../lib\"
                            \"\${_real}/Qt6/plugins/\${_sub}/\${_fn}\")
            list(APPEND _plugfiles \"\${_real}/Qt6/plugins/\${_sub}/\${_fn}\")
        endforeach()
        file(GET_RUNTIME_DEPENDENCIES
            LIBRARIES \${_plugfiles}
            RESOLVED_DEPENDENCIES_VAR _res UNRESOLVED_DEPENDENCIES_VAR _unres
            DIRECTORIES \"${_livim_vcpkg_lib}\"
            POST_EXCLUDE_REGEXES \"^/(usr|lib|lib64)/\" \"ld-linux\")
        foreach(_dep IN LISTS _res)
            get_filename_component(_dn \"\${_dep}\" NAME)
            if(NOT EXISTS \"\${_real}/lib/\${_dn}\")
                file(INSTALL \"\${_dep}\" DESTINATION \"\${_pfx}/lib\" FOLLOW_SYMLINK_CHAIN)
                execute_process(COMMAND \"${PATCHELF_EXECUTABLE}\" --set-rpath \"\\\$ORIGIN\" \"\${_real}/lib/\${_dn}\")
            endif()
        endforeach()
        execute_process(COMMAND \"${PATCHELF_EXECUTABLE}\" --set-rpath \"\\\$ORIGIN/../lib\" \"\${_real}/bin/livim\")
    ")

    # Desktop entry + icons live inside the /opt bundle; the maintainer scripts symlink them into /usr.
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/packaging/assets/livim.desktop"
            DESTINATION share/applications)
    foreach(_sz 16 32 48 64 128 256 512)
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/packaging/assets/icons/livim-${_sz}.png"
                DESTINATION "share/icons/hicolor/${_sz}x${_sz}/apps" RENAME livim.png)
    endforeach()
endif()

# Windows manual deploy: resolve the exe's full DLL closure from the vcpkg bin dir and copy it next
# to the exe, plus the platform plugin and an app-local MSVC runtime.
if (WIN32)
    set(_livim_qt_plugin_src "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/Qt6/plugins")
    set(_livim_vcpkg_bin     "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ".")
    include(InstallRequiredSystemLibraries)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/qt.conf.win" "[Paths]\nPlugins = .\n")
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/qt.conf.win" DESTINATION . RENAME qt.conf)
    install(FILES ${LIVIM_DAWN_RUNTIME_DLLS} DESTINATION .)
    install(CODE "
        if(POLICY CMP0207)
            cmake_policy(SET CMP0207 NEW)
        endif()
        set(_pfx \"\${CMAKE_INSTALL_PREFIX}\")
        file(INSTALL \"${_livim_qt_plugin_src}/platforms/qwindows.dll\" DESTINATION \"\${_pfx}/platforms\")
        file(GET_RUNTIME_DEPENDENCIES
            EXECUTABLES \"\${_pfx}/livim.exe\"
            MODULES     \"\${_pfx}/platforms/qwindows.dll\"
            RESOLVED_DEPENDENCIES_VAR   _res
            UNRESOLVED_DEPENDENCIES_VAR _unres
            DIRECTORIES \"${_livim_vcpkg_bin}\"
            PRE_EXCLUDE_REGEXES  \"api-ms-\" \"ext-ms-\"
            POST_EXCLUDE_REGEXES \"[Ss]ystem32\")
        foreach(_dep IN LISTS _res)
            file(INSTALL \"\${_dep}\" DESTINATION \"\${_pfx}\")
        endforeach()
        list(LENGTH _res _nres)
        message(STATUS \"livim: bundled \${_nres} runtime DLL(s) next to livim.exe\")
        if(_unres)
            message(STATUS \"livim: unresolved (expected to be system DLLs): \${_unres}\")
        endif()
    ")
endif()

set(CPACK_PACKAGE_NAME                "LiViM")
set(CPACK_PACKAGE_VENDOR              "tschnz")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Live video motion and color magnification")
set(CPACK_PACKAGE_VERSION             "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY   "LiViM")
set(CPACK_PACKAGE_EXECUTABLES         livim "LiViM")
set(CPACK_STRIP_FILES TRUE)
set(CPACK_PACKAGE_DIRECTORY           "${CMAKE_SOURCE_DIR}/dist")
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
endif()

# Uniform artifact naming on every OS/format: <Name>-<Version>-<OS>-<Arch>.<ext>
if (WIN32)
    set(LIVIM_OS "Windows")
elseif (APPLE)
    set(LIVIM_OS "macOS")
else()
    set(LIVIM_OS "Linux")
endif()
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _livim_arch)
if (_livim_arch MATCHES "^(amd64|x86_64|x64)$")
    set(LIVIM_ARCH "x86_64")
elseif (_livim_arch MATCHES "^(arm64|aarch64)$")
    set(LIVIM_ARCH "arm64")
else()
    set(LIVIM_ARCH "${CMAKE_SYSTEM_PROCESSOR}")
endif()
set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${PROJECT_VERSION}-${LIVIM_OS}-${LIVIM_ARCH}")

if (WIN32)
    set(CPACK_GENERATOR "ZIP;NSIS")
    set(CPACK_NSIS_PACKAGE_NAME "LiViM")
    set(CPACK_NSIS_EXECUTABLES_DIRECTORY ".")
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
    set(CPACK_NSIS_MUI_ICON    "${CMAKE_CURRENT_SOURCE_DIR}/packaging/assets/livim.ico")
    set(CPACK_NSIS_MUI_UNIICON "${CMAKE_CURRENT_SOURCE_DIR}/packaging/assets/livim.ico")
elseif (APPLE)
    set(CPACK_GENERATOR "DragNDrop")
else()
    # Self-contained under /opt: the bundled Qt/OpenCV/ffmpeg must not shadow system libraries.
    set(CPACK_GENERATOR "TGZ;DEB;RPM")
    set(CPACK_PACKAGING_INSTALL_PREFIX "/opt/${CPACK_PACKAGE_NAME}")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "tschnz <tschnz@users.noreply.github.com>")
    set(CPACK_DEBIAN_PACKAGE_SECTION "video")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_FILE_NAME "${CPACK_PACKAGE_FILE_NAME}.deb")
    # The RPM is self-contained; it must not advertise or require distro-specific dependencies.
    set(CPACK_RPM_PACKAGE_LICENSE     "AGPL-3.0-or-later")
    set(CPACK_RPM_PACKAGE_GROUP       "Applications/Multimedia")
    set(CPACK_RPM_PACKAGE_AUTOREQPROV OFF)
    set(CPACK_RPM_FILE_NAME           "${CPACK_PACKAGE_FILE_NAME}.rpm")

    # Maintainer scripts symlink the /opt bundle into /usr (menu entry, PATH) and remove the links
    # on uninstall. dpkg requires the exec bit on its control scripts.
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/deb/postinst.in" "${CMAKE_CURRENT_BINARY_DIR}/linux/postinst"   @ONLY)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/deb/postrm.in"   "${CMAKE_CURRENT_BINARY_DIR}/linux/postrm"     @ONLY)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/rpm/post.in"     "${CMAKE_CURRENT_BINARY_DIR}/linux/rpm-post"   @ONLY)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/rpm/postun.in"   "${CMAKE_CURRENT_BINARY_DIR}/linux/rpm-postun" @ONLY)
    file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/linux/postinst" "${CMAKE_CURRENT_BINARY_DIR}/linux/postrm"
         PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

    set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
        "${CMAKE_CURRENT_BINARY_DIR}/linux/postinst;${CMAKE_CURRENT_BINARY_DIR}/linux/postrm")
    set(CPACK_RPM_POST_INSTALL_SCRIPT_FILE   "${CMAKE_CURRENT_BINARY_DIR}/linux/rpm-post")
    set(CPACK_RPM_POST_UNINSTALL_SCRIPT_FILE "${CMAKE_CURRENT_BINARY_DIR}/linux/rpm-postun")
endif()

include(CPack)
