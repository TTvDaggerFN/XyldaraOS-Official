cmake_minimum_required(VERSION 3.21)
project(xyldara-lockscreen VERSION 1.0.3 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND_CLIENT REQUIRED wayland-client)
pkg_check_modules(XKBCOMMON REQUIRED xkbcommon)
find_package(Qt6 REQUIRED COMPONENTS Core Gui)
find_library(PAM_LIBRARY pam REQUIRED)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

set(LOCK_PROTOCOL_XML /usr/share/wayland-protocols/staging/ext-session-lock/ext-session-lock-v1.xml)
set(GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${GEN_DIR})

add_custom_command(
    OUTPUT
        ${GEN_DIR}/ext-session-lock-v1-client-protocol.h
        ${GEN_DIR}/ext-session-lock-v1-protocol.c
    COMMAND ${WAYLAND_SCANNER} client-header ${LOCK_PROTOCOL_XML}
            ${GEN_DIR}/ext-session-lock-v1-client-protocol.h
    COMMAND ${WAYLAND_SCANNER} private-code ${LOCK_PROTOCOL_XML}
            ${GEN_DIR}/ext-session-lock-v1-protocol.c
    DEPENDS ${LOCK_PROTOCOL_XML}
    COMMENT "Generating ext-session-lock-v1 protocol code"
    VERBATIM)

add_executable(xyldara-lockscreen
    src/main.cpp
    ${GEN_DIR}/ext-session-lock-v1-protocol.c)

target_include_directories(xyldara-lockscreen PRIVATE
    ${GEN_DIR}
    ${WAYLAND_CLIENT_INCLUDE_DIRS}
    ${XKBCOMMON_INCLUDE_DIRS})

target_link_libraries(xyldara-lockscreen PRIVATE
    Qt6::Core
    Qt6::Gui
    ${WAYLAND_CLIENT_LIBRARIES}
    ${XKBCOMMON_LIBRARIES}
    ${PAM_LIBRARY})

target_compile_options(xyldara-lockscreen PRIVATE -Wall -Wextra -Wno-unused-parameter)
