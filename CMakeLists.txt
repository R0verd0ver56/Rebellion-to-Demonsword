cmake_minimum_required(VERSION 3.21)
project(DanteRebellionSDTSwap VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG/CMakeLists.txt")
	message(FATAL_ERROR "extern/CommonLibSSE-NG is missing (the GitHub workflow clones it).")
endif()

set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
set(COMMONLIB_ENABLE_IPO OFF CACHE BOOL "" FORCE)
set(COMMONLIB_PREBUILT OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/CommonLibSSE-NG EXCLUDE_FROM_ALL)
include(extern/CommonLibSSE-NG/cmake/CommonLibSSE.cmake)

add_commonlibsse_plugin(DanteRebellionSDTSwap
	AUTHOR "derived from Bono Yamato SDT swap"
	VERSION ${PROJECT_VERSION}
	STRUCT_DEPENDENT
	COMPATIBLE_RUNTIMES 1.6.1170 1.7.104
	SOURCES src/main.cpp)
target_include_directories(DanteRebellionSDTSwap PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/common")
target_precompile_headers(DanteRebellionSDTSwap PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/common/PCH.h")
target_compile_definitions(DanteRebellionSDTSwap PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
	target_compile_options(DanteRebellionSDTSwap PRIVATE /utf-8 /permissive- /Zc:__cplusplus /MP /W3)
endif()
