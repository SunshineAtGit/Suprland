cmake_minimum_required(VERSION 3.20)
project(Suprland LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(suprland
    src/main.cpp
    src/bezier.hpp
    src/layout.hpp
    src/overlay.hpp
    src/zebar_ipc.hpp
)

if(MSVC)
    target_compile_options(suprland PRIVATE /utf-8)
endif()

target_compile_definitions(suprland PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(suprland PRIVATE
    user32
    gdi32
    dwmapi
    d3d11
    dxgi
    d2d1
    dcomp
    shell32
    ws2_32
    bcrypt
)

add_custom_command(TARGET suprland POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_SOURCE_DIR}/suprland.conf"
    "$<TARGET_FILE_DIR:suprland>/suprland.conf"
)