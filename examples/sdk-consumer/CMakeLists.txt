# A starter CMake project that uses the prebuilt JUI SDK.
#
#   cmake -S . -B build -A x64 -DCMAKE_PREFIX_PATH=C:/path/to/jui-0.1.0-windows-x64
#   cmake --build build --config Release
#   build\Release\my-app.exe
cmake_minimum_required(VERSION 3.24)
project(my-app LANGUAGES C CXX)

find_package(JUI 0.1 CONFIG REQUIRED)

add_executable(my-app main.c)
set_target_properties(my-app PROPERTIES C_STANDARD 11)
target_link_libraries(my-app PRIVATE JUI::NativeUI)

# Ship the stylesheet next to the program, like a .css file next to a page.
add_custom_command(TARGET my-app POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/app.jss" "$<TARGET_FILE_DIR:my-app>")
