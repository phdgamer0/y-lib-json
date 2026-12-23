cmake_minimum_required(VERSION 3.16)
project(y-lib-json)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
include(FetchContent)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/archive/refs/tags/v3.11.3.zip
)
FetchContent_Declare(
    yyjson
    URL https://github.com/ibireme/yyjson/archive/refs/tags/0.13.0.tar.gz
    URL_HASH SHA256=34e0f62a2bc11ab20d601e8ca1cc2b2079503aa45119a19133d89d19b94a0fae
)
FetchContent_MakeAvailable(nlohmann_json yyjson)
set_target_properties(yyjson PROPERTIES POSITION_INDEPENDENT_CODE ON)
# y-- source tree to compile against; yenv passes its installed toolchain
set(YLANG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../y---lang" CACHE PATH "y-- source directory")
set(YLIB_KIT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../y-lib-kit" CACHE PATH "folder of ymmlib.hpp")
add_library(y-json SHARED module.cpp)
# symbols come from the ymm process at load time
if(APPLE)
    target_link_options(y-json PRIVATE -undefined dynamic_lookup)
endif()
target_include_directories(y-json PRIVATE ${YLANG_DIR}/include ${YLANG_DIR}/include/ylang ${YLANG_DIR}/src ${YLIB_KIT_DIR} ${nlohmann_json_SOURCE_DIR}/include)
target_link_libraries(y-json PRIVATE yyjson)
