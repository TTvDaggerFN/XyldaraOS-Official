cmake_minimum_required(VERSION 3.21)
project(xyldara-xyr-sample VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Gui Qml Quick)

add_executable(xyldara-xyr-sample src/main.cpp qml.qrc)
target_link_libraries(xyldara-xyr-sample PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick)
