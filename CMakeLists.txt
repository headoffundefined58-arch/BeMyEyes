cmake_minimum_required(VERSION 3.21)
project(BeMyEyes LANGUAGES CXX VERSION 1.0.0)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Host CRT is /MD; must pair with vcpkg triplet x64-windows-static-md.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

option(ENABLE_SKYRIM_SE "Skyrim SE (1.5.x)" ON)
option(ENABLE_SKYRIM_AE "Skyrim AE (1.6.x)" ON)
option(ENABLE_SKYRIM_VR "Skyrim VR" OFF)

set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SKSE_SUPPORT_XBYAK OFF CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_SE "${ENABLE_SKYRIM_SE}" CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE "${ENABLE_SKYRIM_AE}" CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR "${ENABLE_SKYRIM_VR}" CACHE BOOL "" FORCE)

add_subdirectory(external/CommonLibSSE-NG CommonLibSSE)

set(SOURCES
    src/main.cpp
    src/CameraController.cpp
    src/Settings.cpp
)

add_library(BeMyEyes SHARED ${SOURCES})
target_compile_features(BeMyEyes PRIVATE cxx_std_23)
target_link_libraries(BeMyEyes PRIVATE CommonLibSSE::CommonLibSSE)

set_target_properties(BeMyEyes PROPERTIES
    PREFIX ""
    OUTPUT_NAME "BeMyEyes"
    SUFFIX ".dll"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
)

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8 /EHsc /bigobj)
    add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS)
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} /Zi /FS")
    set(CMAKE_SHARED_LINKER_FLAGS_RELEASE "${CMAKE_SHARED_LINKER_FLAGS_RELEASE} /DEBUG:FULL")
endif()
