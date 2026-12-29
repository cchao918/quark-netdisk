cmake_minimum_required(VERSION 3.16)
project(quark-netdisk LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt5 REQUIRED COMPONENTS Widgets Network)
find_package(PkgConfig REQUIRED)
pkg_check_modules(CURL REQUIRED libcurl)
pkg_check_modules(FUSE3 REQUIRED fuse3)
add_executable(quark-netdisk
  src/main.cpp src/config.cpp src/quarkapi.cpp src/transfer.cpp src/syncmanager.cpp src/mainwindow.cpp
  resources/app.qrc)
target_include_directories(quark-netdisk PRIVATE src ${CURL_INCLUDE_DIRS})
target_link_libraries(quark-netdisk PRIVATE Qt5::Widgets Qt5::Network ${CURL_LIBRARIES})
target_compile_options(quark-netdisk PRIVATE -O2 -Wall)

add_executable(quarkfs
  src/quarkfs.cpp src/config.cpp src/quarkapi.cpp)
target_include_directories(quarkfs PRIVATE src ${CURL_INCLUDE_DIRS} ${FUSE3_INCLUDE_DIRS})
target_link_libraries(quarkfs PRIVATE Qt5::Core Qt5::Network ${CURL_LIBRARIES} ${FUSE3_LIBRARIES})
target_compile_options(quarkfs PRIVATE -O2 -Wall)
