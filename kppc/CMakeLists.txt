cmake_minimum_required(VERSION 3.25)

project(kppc LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)

FetchContent_Declare(
    kpp
    GIT_REPOSITORY https://github.com/trindadedev13/kpp.git
    GIT_TAG main)

set(KPP_SHARED OFF)
FetchContent_MakeAvailable(kpp)

add_executable(kppc
    src/main.cpp
    src/c_compiler.cpp)

target_include_directories(kppc
    PRIVATE
    include)

target_link_libraries(kppc
    PRIVATE
    kpp_static)

target_compile_features(kppc
    PRIVATE
    cxx_std_23)

target_compile_definitions(kppc
    PRIVATE
    KPP_RT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/runtime")
