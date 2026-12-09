cmake_minimum_required(VERSION 3.24)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(JuicerNativeUIGraphics LANGUAGES C CXX)
    include(CTest)
    # Graphics-only fixtures use the same archive name and public C header.
    add_library(JuicerNativeUI STATIC)
    add_library(JUI::NativeUI ALIAS JuicerNativeUI)
    target_include_directories(JuicerNativeUI PUBLIC ../include)
    target_compile_features(JuicerNativeUI PRIVATE cxx_std_17)
    set_target_properties(JuicerNativeUI PROPERTIES AUTOMOC OFF CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(JuicerNativeUI PRIVATE /W4 /permissive-)
    else()
        target_compile_options(JuicerNativeUI PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

option(JGE_BUILD_D3D11 "Build the Windows Direct3D 11 backend" ${WIN32})
target_sources(JuicerNativeUI PRIVATE
    src/core/Device.cpp
    src/core/Surface.cpp
    src/core/Resources.cpp
    src/core/Render.cpp
    src/core/Composition.cpp
    src/core/Completion.cpp)
target_include_directories(JuicerNativeUI PRIVATE . src/core)

if(JGE_BUILD_D3D11)
    if(NOT WIN32)
        message(FATAL_ERROR "JGE_BUILD_D3D11 requires the Windows SDK")
    endif()
    target_sources(JuicerNativeUI PRIVATE
        backends/d3d11/Device.cpp
        backends/d3d11/Surface.cpp
        backends/d3d11/Composition.cpp
        backends/d3d11/FrameWait.cpp
        backends/d3d11/Resources.cpp
        backends/d3d11/Interop.cpp
        backends/d3d11/Pipeline.cpp
        backends/d3d11/Render.cpp
        backends/d3d11/Completion.cpp)
    target_compile_definitions(JuicerNativeUI PRIVATE JGE_HAS_D3D11 WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(JuicerNativeUI PRIVATE d3d11 dxgi dcomp dwmapi user32)
    include(cmake/Dxbc.cmake)
else()
    target_sources(JuicerNativeUI PRIVATE src/core/Unsupported.cpp)
endif()

if(BUILD_TESTING)
    add_executable(JuicerGpuContracts tests/Contracts.c)
    set_target_properties(JuicerGpuContracts PROPERTIES AUTOMOC OFF)
    target_compile_features(JuicerGpuContracts PRIVATE c_std_11)
    target_link_libraries(JuicerGpuContracts PRIVATE JUI::NativeUI)
    add_test(NAME jge_c_contract COMMAND JuicerGpuContracts)
    if(JGE_BUILD_D3D11)
        # Produce native DXBC for the pixel fixture without runtime compilation.
        add_executable(JuicerGpuWindowsTests tests/Windows.cpp tests/Drawing.cpp)
        jge_dxbc_header(JuicerGpuWindowsTests tests/Drawing.hlsl Drawing_vs drawing_vs vs_4_0 vertexMain)
        jge_dxbc_header(JuicerGpuWindowsTests tests/Drawing.hlsl Drawing_ps drawing_ps ps_4_0 fragmentMain)
        set_target_properties(JuicerGpuWindowsTests PROPERTIES AUTOMOC OFF)
        target_compile_features(JuicerGpuWindowsTests PRIVATE cxx_std_17)
        target_compile_definitions(JuicerGpuWindowsTests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
        target_include_directories(JuicerGpuWindowsTests PRIVATE backends/d3d11 src/core)
        target_link_libraries(JuicerGpuWindowsTests PRIVATE JUI::NativeUI)
        add_test(NAME jge_d3d11_hardware COMMAND JuicerGpuWindowsTests --hardware)
        add_test(NAME jge_d3d11_warp COMMAND JuicerGpuWindowsTests --warp)
        set_tests_properties(jge_d3d11_hardware PROPERTIES SKIP_RETURN_CODE 77)
        set_tests_properties(jge_d3d11_hardware jge_d3d11_warp PROPERTIES TIMEOUT 20)
    else()
        target_compile_definitions(JuicerGpuContracts PRIVATE JGE_TEST_HEADLESS)
    endif()
    set_tests_properties(jge_c_contract PROPERTIES TIMEOUT 10)
endif()
