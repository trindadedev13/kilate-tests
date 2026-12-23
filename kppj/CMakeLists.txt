cmake_minimum_required(VERSION 3.25)

project(kppj LANGUAGES C CXX)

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

add_executable(kppj
    src/main.cpp
    src/jvm_compiler.cpp)

target_include_directories(kppj
    PRIVATE
    include)

target_link_libraries(kppj
    PRIVATE
    kpp_static)

target_compile_features(kppj
    PRIVATE
    cxx_std_23)

target_compile_definitions(kppj
    PRIVATE
    KPP_RT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/runtime")

# backend JVM: precisa de um JDK 21+ na hora de usar --jvm
find_package(Java 21 COMPONENTS Development QUIET)
set(KPP_JAVAC "javac")
set(KPP_JAVAC_FLAGS "")
set(KPP_JAVA_FLAGS "--enable-native-access=ALL-UNNAMED")
if(Java_FOUND)
    set(KPP_JAVAC "${Java_JAVAC_EXECUTABLE}")
    if(Java_VERSION_MAJOR EQUAL 21) # no 21, java.lang.foreign ainda é preview
        set(KPP_JAVAC_FLAGS "--enable-preview --source 21")
        string(APPEND KPP_JAVA_FLAGS " --enable-preview")
    endif()
endif()

target_compile_definitions(kppj
    PRIVATE
    KPP_JAVAC="${KPP_JAVAC}"
    KPP_JAVAC_FLAGS="${KPP_JAVAC_FLAGS}"
    KPP_JAVA_FLAGS="${KPP_JAVA_FLAGS}")
