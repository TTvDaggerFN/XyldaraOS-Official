cmake_minimum_required(VERSION 3.21)
project(xyldara-browser VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Qml Quick WebEngineCore WebEngineQuick)

add_executable(xyldara-browser src/main.cpp)
target_link_libraries(xyldara-browser PRIVATE
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::WebEngineCore Qt6::WebEngineQuick)
