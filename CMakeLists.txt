cmake_minimum_required(VERSION 3.16)
project(WayClicker LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET wayland-client xkbcommon)

qt_standard_project_setup()

find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

set(PROTO_XML ${CMAKE_CURRENT_SOURCE_DIR}/xx-hotkey-v1.xml)
set(PROTO_H   ${CMAKE_CURRENT_BINARY_DIR}/xx-hotkey-v1-client-protocol.h)
set(PROTO_C   ${CMAKE_CURRENT_BINARY_DIR}/xx-hotkey-v1-protocol.c)

add_custom_command(
    OUTPUT ${PROTO_H} ${PROTO_C}
    COMMAND ${WAYLAND_SCANNER} client-header ${PROTO_XML} ${PROTO_H}
    COMMAND ${WAYLAND_SCANNER} private-code  ${PROTO_XML} ${PROTO_C}
    DEPENDS ${PROTO_XML}
    VERBATIM
)

qt_add_executable(WayClicker
    main.cpp
    ${PROTO_C}
    ${PROTO_H}
)

target_include_directories(WayClicker PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(WayClicker PRIVATE Qt6::Widgets PkgConfig::WAYLAND)
