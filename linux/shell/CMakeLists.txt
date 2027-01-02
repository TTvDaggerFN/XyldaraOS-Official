cmake_minimum_required(VERSION 3.21)
project(xyldara-shell VERSION 1.0.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Gui Qml Quick)
find_package(LayerShellQt REQUIRED)

add_executable(xyldara-shell src/main.cpp)
target_link_libraries(xyldara-shell PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick LayerShellQt::Interface)
