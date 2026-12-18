cmake_minimum_required(VERSION 3.24)
# Honor CMAKE_MSVC_DEBUG_INFORMATION_FORMAT so the Debug archive carries its
# own debug info (/Z7) instead of a separate compiler PDB.
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
endif()
set(jui_standalone OFF)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(jui_standalone ON)
    project(JuicerNativeUI VERSION 0.1.0 LANGUAGES C CXX)
    include(CTest)
    # Preserve the standalone executable locations when examples are grouped.
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    if(MSVC)
        # The example can run from a single EXE with the Windows SDK DLLs.
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
            CACHE STRING "MSVC runtime for the standalone build")
        set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
    endif()
endif()

# JGE sources are compiled into the same archive as the rest of JUI.
# Static linkage selects only the objects a consumer calls.
# The whole framework ships as one archive, jui.lib, and one header, jui.h.
add_library(JuicerNativeUI STATIC)
add_library(JUI::NativeUI ALIAS JuicerNativeUI)
# C callers need C11 (for _Generic and __VA_OPT__ in the jui.h shorthands).
target_compile_features(JuicerNativeUI INTERFACE c_std_11)
set_target_properties(JuicerNativeUI PROPERTIES OUTPUT_NAME jui DEBUG_POSTFIX d)
# CMake consumers get the asset/stylesheet embedding helpers with the target.
include("${CMAKE_CURRENT_LIST_DIR}/EmbedFiles.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/EmbedStylesheet.cmake")
target_include_directories(JuicerNativeUI PUBLIC include PRIVATE src src/layout platform/windows)
target_sources(JuicerNativeUI PRIVATE
    src/json/Reader.cpp
    src/json/Writer.cpp
    src/encoding/Base64.cpp
    src/encoding/Deflate.cpp
    src/values/Url.cpp
    src/values/VersionNumber.cpp)
target_compile_features(JuicerNativeUI PRIVATE cxx_std_17)
set_target_properties(JuicerNativeUI PROPERTIES AUTOMOC OFF CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(JuicerNativeUI PRIVATE /W4 /permissive-)
else()
    target_compile_options(JuicerNativeUI PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_subdirectory("Juicer GPU Engine" jge)
# Keep the portable JGE target for desktop builds with the Win32 backend disabled.
if(NOT jui_standalone AND NOT JGE_BUILD_D3D11)
    return()
endif()
if(NOT WIN32)
    message(FATAL_ERROR "JUI currently requires the Win32 host")
endif()
if(NOT JGE_BUILD_D3D11)
    message(FATAL_ERROR "JUI requires JGE's hardware D3D11 backend on Windows")
endif()

target_sources(JuicerNativeUI PRIVATE
    src/layout/core/Style.cpp
    src/layout/core/View.cpp
    src/layout/core/List.cpp
    src/layout/core/Tabs.cpp
    src/layout/core/ScrollBar.cpp
    src/layout/core/Split.cpp
    src/style/Parser.cpp
    src/style/Resolve.cpp
    src/style/Theme.cpp
    src/layout/Layout.cpp
    src/render/Text.cpp
    src/render/TextCache.cpp
    src/render/Scene.cpp
    src/render/Motion.cpp
    src/render/ListScene.cpp
    src/render/TabScene.cpp
    src/render/Tree.cpp
    src/render/Icon.cpp
    src/render/Curve.cpp
    src/assets/Embedded.cpp
    src/render/Drawing.cpp
    src/render/Label.cpp
    src/render/Painter.cpp
    src/render/PainterRegion.cpp
    src/render/PainterBlob.cpp
    src/render/PainterGeometry.cpp
    src/render/PainterText.cpp
    src/render/GlyphAtlas.cpp
    platform/windows/host/Window.cpp
    platform/windows/host/Backdrop.cpp
    platform/windows/host/OwnerCapture.cpp
    platform/windows/host/Pages.cpp
    platform/windows/host/Frame.cpp
    platform/windows/controls/Choice.cpp
    platform/windows/controls/CommandMenu.cpp
    platform/windows/controls/CommandPalette.cpp
    platform/windows/controls/Prompt.cpp
    platform/windows/controls/Tooltip.cpp
    platform/windows/controls/ChoiceSearch.cpp
    platform/windows/controls/TabsInput.cpp
    platform/windows/controls/SplitInput.cpp
    platform/windows/controls/DividerInput.cpp
    platform/windows/controls/ScrubInput.cpp
    platform/windows/services/Dialogs.cpp
    platform/windows/services/DragData.cpp
    platform/windows/services/DragDrop.cpp
    platform/windows/services/Dispatch.cpp
    platform/windows/services/SystemMedia.cpp
    platform/windows/services/WorkQueue.cpp
    platform/windows/services/DirectoryWatch.cpp
    platform/windows/services/DirectoryListing.cpp
    platform/windows/services/PathText.cpp
    platform/windows/services/Text.cpp
    platform/windows/services/FileAccess.cpp
    platform/windows/services/FileLock.cpp
    platform/windows/services/Library.cpp
    platform/windows/services/Time.cpp
    platform/windows/services/WindowsPaths.cpp
    platform/windows/services/AtomicFile.cpp
    platform/windows/services/Process.cpp
    platform/windows/services/ProcessLaunch.cpp
    platform/windows/services/Timer.cpp
    platform/windows/services/TimerObject.cpp
    platform/windows/services/Settings.cpp
    platform/windows/services/Svg.cpp
    platform/windows/services/SvgStyle.cpp
    platform/windows/services/ImageDecode.cpp
    platform/windows/services/Raster.cpp
    platform/windows/services/Font.cpp
    platform/windows/services/FontCatalog.cpp
    platform/windows/services/GlyphCoverage.cpp
    platform/windows/text/Fonts.cpp
    platform/windows/text/Layout.cpp
    platform/windows/text/Geometry.cpp
    platform/windows/text/Draw.cpp
    platform/windows/text/RenderParameters.cpp
    platform/windows/canvas/Canvas.cpp
    platform/windows/canvas/CanvasView.cpp
    platform/windows/frames/FrameSchedule.cpp
    platform/windows/frames/GeometryFrame.cpp
    platform/windows/styles/Styles.cpp
    platform/windows/styles/StyleWatch.cpp
    platform/windows/host/Accessibility.cpp
    platform/windows/host/CanvasAccessibility.cpp
    platform/windows/controls/ListAccessibility.cpp
    platform/windows/controls/TextInput.cpp
    platform/windows/host/Input.cpp
    platform/windows/input/Input.cpp
    platform/windows/input/Port.cpp
    platform/windows/input/Pointer.cpp
    platform/windows/input/Text.cpp
    platform/windows/input/Clipboard.cpp
    platform/windows/input/Grapheme.cpp
    platform/windows/controls/ListInput.cpp
    platform/windows/controls/ListHorizontal.cpp
    platform/windows/host/Modal.cpp
    platform/windows/shell/Shell.cpp
    platform/windows/shell/ShellInput.cpp
    platform/windows/shell/ShellPaint.cpp
    platform/windows/shell/ShellArtwork.cpp
    platform/windows/shell/ShellAccessibility.cpp)
target_compile_definitions(JuicerNativeUI PRIVATE JUI_BUILDING WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_link_libraries(JuicerNativeUI PRIVATE d2d1 d3d11 dxgi runtimeobject dwrite user32 gdi32 oleacc oleaut32 ole32 shell32 uuid imm32 dwmapi windowscodecs shlwapi comctl32 advapi32 uxtheme)
set(shape_includes "${CMAKE_CURRENT_SOURCE_DIR}/src/render/TextCoverage.hlsli;${CMAKE_CURRENT_SOURCE_DIR}/src/render/Shapes.hlsli")
jge_dxbc_header(JuicerNativeUI src/render/Painter.hlsl JuiPainter_vs jui_painter_vs vs_4_0 vertexMain "${shape_includes}")
jge_dxbc_header(JuicerNativeUI src/render/Painter.hlsl JuiPainter_ps jui_painter_ps ps_4_0 fragmentMain "${shape_includes}")
jge_dxbc_header(JuicerNativeUI src/render/Painter.hlsl JuiPainterLcd_ps jui_painter_lcd_ps ps_4_0 lcdMain "${shape_includes}")
jge_dxbc_header(JuicerNativeUI src/render/Scene.hlsl JuiScene_vs jui_scene_vs vs_4_0 vertexMain "${shape_includes}")
# Smooth rounded union of row boxes (jui_painter_blob, src/render/PainterBlob.cpp).
jge_dxbc_header(JuicerNativeUI src/render/Blob.hlsl JuiBlob_ps jui_blob_ps ps_4_0 fragmentMain "${shape_includes}")
jge_dxbc_header(JuicerNativeUI src/render/Scene.hlsl JuiScene_ps jui_scene_ps ps_4_0 fragmentMain "${shape_includes}")
jge_dxbc_header(JuicerNativeUI src/render/Scene.hlsl JuiSceneLcd_ps jui_scene_lcd_ps ps_4_0 lcdMain "${shape_includes}")
# Backdrop blur, glass and the composed-frame copy (see src/render/Effects.hlsl).
jge_dxbc_header(JuicerNativeUI src/render/Effects.hlsl JuiCopy_ps jui_copy_ps ps_4_0 copyMain "${shape_includes}")
jge_dxbc_header(JuicerNativeUI src/render/Effects.hlsl JuiBlurDown_ps jui_blur_down_ps ps_4_0 downMain "${shape_includes}")
jge_dxbc_header(JuicerNativeUI src/render/Effects.hlsl JuiBlurUp_ps jui_blur_up_ps ps_4_0 upMain "${shape_includes}")
jge_dxbc_header(JuicerNativeUI src/render/Effects.hlsl JuiGlass_ps jui_glass_ps ps_4_0 glassMain "${shape_includes}")

option(JUI_BUILD_EXAMPLES "Build the standalone JUI examples and their fixture" ${jui_standalone})
if(JUI_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(BUILD_TESTING)
    add_executable(JuicerJuiProcessTests tests/Process.cpp)
    target_compile_features(JuicerJuiProcessTests PRIVATE cxx_std_17)
    target_compile_definitions(JuicerJuiProcessTests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_link_libraries(JuicerJuiProcessTests PRIVATE JUI::NativeUI)
    set_target_properties(JuicerJuiProcessTests PROPERTIES AUTOMOC OFF)
    add_test(NAME jui_win32_process COMMAND JuicerJuiProcessTests)
    set_tests_properties(jui_win32_process PROPERTIES TIMEOUT 25)

    # Parser/cascade checks exercise public C linkage without opening a GPU.
    add_executable(JuicerJuiStyleTests tests/Styles.cpp tests/StylesView.c)
    target_compile_features(JuicerJuiStyleTests PRIVATE cxx_std_17 c_std_11)
    target_compile_definitions(JuicerJuiStyleTests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_include_directories(JuicerJuiStyleTests PRIVATE src)
    target_link_libraries(JuicerJuiStyleTests PRIVATE JUI::NativeUI psapi)
    set_target_properties(JuicerJuiStyleTests PROPERTIES AUTOMOC OFF)
    add_test(NAME jui_stylesheet_contracts COMMAND JuicerJuiStyleTests)
    add_executable(JuicerJuiPaletteTests tests/CommandPalette.cpp)
    target_compile_features(JuicerJuiPaletteTests PRIVATE cxx_std_17)
    target_link_libraries(JuicerJuiPaletteTests PRIVATE JUI::NativeUI)
    set_target_properties(JuicerJuiPaletteTests PROPERTIES AUTOMOC OFF)
    add_test(NAME jui_command_palette COMMAND JuicerJuiPaletteTests)
    set_tests_properties(jui_stylesheet_contracts PROPERTIES TIMEOUT 20)

    add_executable(JuicerJuiShellTests tests/Shell.cpp)
    target_compile_features(JuicerJuiShellTests PRIVATE cxx_std_17)
    target_compile_definitions(JuicerJuiShellTests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_link_libraries(JuicerJuiShellTests PRIVATE JUI::NativeUI ole32)
    set_target_properties(JuicerJuiShellTests PROPERTIES AUTOMOC OFF)
    add_test(NAME jui_win32_shell COMMAND JuicerJuiShellTests)
    set_tests_properties(jui_win32_shell PROPERTIES TIMEOUT 20)

    add_executable(JuicerJuiPainterTests tests/Painter.cpp tests/PainterScene.c)
    target_compile_features(JuicerJuiPainterTests PRIVATE cxx_std_17 c_std_11)
    target_compile_definitions(JuicerJuiPainterTests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(JuicerJuiPainterTests PRIVATE JUI::NativeUI)
    jge_dxbc_header(JuicerJuiPainterTests tests/RegionShader.hlsl JuiRegionTest_ps jui_region_test_ps ps_4_0 fragmentMain)
    set_target_properties(JuicerJuiPainterTests PROPERTIES AUTOMOC OFF)
    add_test(NAME jui_painter_hardware COMMAND JuicerJuiPainterTests --hardware)
    add_test(NAME jui_painter_warp COMMAND JuicerJuiPainterTests --warp)
    set_tests_properties(jui_painter_hardware PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(jui_painter_hardware jui_painter_warp PROPERTIES TIMEOUT 20)
endif()

if(BUILD_TESTING AND JUI_BUILD_EXAMPLES)
    add_executable(JuicerJuiWindowsTests tests/Windows.cpp tests/StyleWindows.cpp tests/FormWindows.cpp tests/ListWindows.cpp)
    target_compile_features(JuicerJuiWindowsTests PRIVATE cxx_std_17)
    target_compile_definitions(JuicerJuiWindowsTests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_include_directories(JuicerJuiWindowsTests PRIVATE src src/layout platform/windows)
    target_link_libraries(JuicerJuiWindowsTests PRIVATE JuicerJuiCalculatorView dwmapi gdi32 psapi)
    set_target_properties(JuicerJuiWindowsTests PROPERTIES AUTOMOC OFF)
    add_test(NAME jui_win32_hardware_calculator COMMAND JuicerJuiWindowsTests)
    add_test(NAME jui_win32_forms COMMAND JuicerJuiWindowsTests --forms)
    set_tests_properties(jui_win32_hardware_calculator PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    set_tests_properties(jui_win32_forms PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
endif()
if(BUILD_TESTING)
    # Text quality sample: renders fixed lines and records the composed window
    # for comparison with another renderer's capture (tests/TextSample.cpp).
    add_executable(JuicerJuiTextSample tests/TextSample.cpp)
    target_compile_features(JuicerJuiTextSample PRIVATE cxx_std_17)
    target_compile_definitions(JuicerJuiTextSample PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_link_libraries(JuicerJuiTextSample PRIVATE JUI::NativeUI gdi32 ole32)
    set_target_properties(JuicerJuiTextSample PROPERTIES AUTOMOC OFF)
    # JSS rendering sample: radius, borders, shadows, gradients, stack layers
    # and glass from a stylesheet, recorded from the composed window.
    add_executable(JuicerJuiStyleSample tests/StyleSample.cpp)
    target_compile_features(JuicerJuiStyleSample PRIVATE cxx_std_17)
    target_compile_definitions(JuicerJuiStyleSample PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_link_libraries(JuicerJuiStyleSample PRIVATE JUI::NativeUI gdi32 ole32)
    set_target_properties(JuicerJuiStyleSample PROPERTIES AUTOMOC OFF)
endif()

# jui.dll: the C API for GCC, Clang, other languages and dynamic linking.
# It carries its own runtime (when built with /MT) and only plain C exports.
option(JUI_BUILD_DLL "Build jui.dll with the C API" ${jui_standalone})
if(JUI_BUILD_DLL AND MSVC)
    set(jui_def "${CMAKE_CURRENT_BINARY_DIR}/jui-$<CONFIG>.def")
    add_custom_command(OUTPUT "${jui_def}"
        COMMAND "${CMAKE_COMMAND}" "-DLINKER=${CMAKE_LINKER}" "-DLIBRARY=$<TARGET_FILE:JuicerNativeUI>"
                "-DOUTPUT=${jui_def}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/JuiDllExports.cmake"
        DEPENDS JuicerNativeUI "${CMAKE_CURRENT_SOURCE_DIR}/cmake/JuiDllExports.cmake"
        COMMENT "Listing the C functions jui.dll exports" VERBATIM)
    add_library(JuicerNativeUIShared SHARED cmake/JuiDll.c "${jui_def}")
    target_link_libraries(JuicerNativeUIShared PRIVATE JuicerNativeUI)
    target_link_options(JuicerNativeUIShared PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:JuicerNativeUI>")
    # jui.dll beside jui_dll.lib (its import library), so jui.lib stays the static library.
    set_target_properties(JuicerNativeUIShared PROPERTIES OUTPUT_NAME jui ARCHIVE_OUTPUT_NAME jui_dll DEBUG_POSTFIX d)
endif()

# SDK package: one library, one header, one reference document, and a CMake
# package so consumers can call find_package(JUI).
#   cmake --install <build> --config Release --component SDK --prefix <dir>
# produces <dir>/lib/jui.lib (juid.lib for Debug), <dir>/include/jui.h,
# <dir>/doc/jui.md and <dir>/lib/cmake/JUI. JUI_SDK_LIBDIR places the archive
# elsewhere, e.g. lib/md for the DLL-runtime flavor (scripts/package.ps1).
# A parent project that builds JUI from source does not install the SDK.
option(JUI_INSTALL_SDK "Install jui.lib, jui.h and jui.md" ${jui_standalone})
set(JUI_SDK_LIBDIR "lib" CACHE STRING "SDK directory for jui.lib")
if(JUI_INSTALL_SDK)
    include(CMakePackageConfigHelpers)
    install(TARGETS JuicerNativeUI ARCHIVE DESTINATION "${JUI_SDK_LIBDIR}" COMPONENT SDK)
    # One jui.dll for every compiler: the static-runtime Release build.
    option(JUI_SDK_DLL "Install jui.dll and its import library with the SDK" ON)
    if(JUI_SDK_DLL AND TARGET JuicerNativeUIShared)
        install(TARGETS JuicerNativeUIShared CONFIGURATIONS Release
                RUNTIME DESTINATION bin ARCHIVE DESTINATION bin COMPONENT SDK)
    endif()
    install(FILES include/jui.h DESTINATION include COMPONENT SDK)
    install(FILES docs/sdk.md DESTINATION doc RENAME jui.md COMPONENT SDK)
    install(FILES LICENSE DESTINATION . COMPONENT SDK)
    install(FILES src/render/licenses/Microsoft-Terminal-MIT.txt DESTINATION licenses COMPONENT SDK)
    configure_file(cmake/JUIConfig.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/JUIConfig.cmake" @ONLY)
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/JUIConfigVersion.cmake"
        VERSION ${PROJECT_VERSION} COMPATIBILITY SameMinorVersion)
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/JUIConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/JUIConfigVersion.cmake"
        EmbedFiles.cmake
        EmbedStylesheet.cmake
        "Juicer GPU Engine/cmake/Dxbc.cmake"
        DESTINATION lib/cmake/JUI COMPONENT SDK)
endif()
