cmake_minimum_required(VERSION 3.20)
project(Suprland LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(SUPRLAND_BUILD_INSTALLER "Build self-contained Suprland-Setup.exe installer" ON)

add_executable(suprland
    src/main.cpp
    src/suprland.rc
)

if(MSVC)
    target_compile_options(suprland PRIVATE /utf-8 /W4)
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
    d3dcompiler
    dxgi
    d2d1
    dwrite
    dcomp
    shell32
    ws2_32
    bcrypt
    advapi32
)

add_custom_command(TARGET suprland POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_SOURCE_DIR}/suprland.conf"
    "$<TARGET_FILE_DIR:suprland>/suprland.conf"
)

add_executable(suprctl
    src/suprctl.cpp
)

if(MSVC)
    target_compile_options(suprctl PRIVATE /utf-8 /W4)
endif()

target_compile_definitions(suprctl PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(suprctl PRIVATE
    ws2_32
    bcrypt
)

if(SUPRLAND_BUILD_INSTALLER AND WIN32)
    enable_language(RC)
    set(SUPRLAND_INSTALLER_RES "${CMAKE_CURRENT_BINARY_DIR}/installer.res")
    add_custom_command(
        OUTPUT "${SUPRLAND_INSTALLER_RES}"
        COMMAND "${CMAKE_RC_COMPILER}" /nologo
                /I "$<TARGET_FILE_DIR:suprland>"
                /I "${CMAKE_SOURCE_DIR}"
                /I "${CMAKE_SOURCE_DIR}/src"
                /fo "${SUPRLAND_INSTALLER_RES}"
                "${CMAKE_SOURCE_DIR}/src/installer.rc"
        DEPENDS
                suprland
                suprctl
                "${CMAKE_SOURCE_DIR}/src/installer.rc"
                "${CMAKE_SOURCE_DIR}/src/suprland.ico"
                "${CMAKE_SOURCE_DIR}/suprland.conf"
        VERBATIM
    )
    add_custom_target(suprland_installer_res DEPENDS "${SUPRLAND_INSTALLER_RES}")

    add_executable(Suprland-Setup
        src/installer.cpp
        "${SUPRLAND_INSTALLER_RES}"
    )
    set_source_files_properties("${SUPRLAND_INSTALLER_RES}" PROPERTIES
        EXTERNAL_OBJECT TRUE
        GENERATED TRUE
    )
    add_dependencies(Suprland-Setup suprland_installer_res)

    if(MSVC)
        target_compile_options(Suprland-Setup PRIVATE /utf-8 /W4)
    endif()

    target_compile_definitions(Suprland-Setup PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )

    target_link_libraries(Suprland-Setup PRIVATE
        user32
        advapi32
        shell32
        ole32
        uuid
    )
endif()