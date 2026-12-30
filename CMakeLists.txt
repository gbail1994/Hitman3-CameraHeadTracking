cmake_minimum_required(VERSION 3.20)
project(HeadProbe CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

set(ZHM_SDK "" CACHE PATH "Folder where you extracted DevPkg-ZHMModSDK")
if(NOT EXISTS "${ZHM_SDK}/CMakeLists.txt")
    message(FATAL_ERROR "Set ZHM_SDK to the extracted DevPkg-ZHMModSDK folder")
endif()
add_subdirectory("${ZHM_SDK}" ZHMModSDK)

# The SDK headers need Microsoft's DirectX-Headers (downloaded on first configure).
include(FetchContent)
FetchContent_Declare(dxheaders
    URL https://codeload.github.com/microsoft/DirectX-Headers/zip/refs/tags/v1.615.0
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR do-not-build)
FetchContent_MakeAvailable(dxheaders)

add_library(HeadProbe SHARED HeadProbe.cpp)
target_include_directories(HeadProbe PRIVATE "${dxheaders_SOURCE_DIR}/include")
target_compile_options(HeadProbe PRIVATE /utf-8)
target_compile_definitions(HeadProbe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(HeadProbe PRIVATE ZHMModSDK implot)
