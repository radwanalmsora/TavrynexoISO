cmake_minimum_required(VERSION 3.20)
project(TavrynexoISO LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# static runtime -> a single self-contained .exe, no VC++ redistributable needed
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(TavrynexoISO WIN32
    src/main.cpp
    src/iso_core.cpp
    res/app.rc)

target_include_directories(TavrynexoISO PRIVATE src res)
target_compile_definitions(TavrynexoISO PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS _WIN32_WINNT=0x0A00)

if(MSVC)
    target_compile_options(TavrynexoISO PRIVATE /utf-8 /W3 /EHsc /permissive- /MP)
    target_link_options(TavrynexoISO PRIVATE /MANIFEST:NO)   # the manifest is embedded by res/app.rc
else()
    target_compile_options(TavrynexoISO PRIVATE -Wall)
    target_link_options(TavrynexoISO PRIVATE -static -mwindows)
endif()

target_link_libraries(TavrynexoISO PRIVATE
    comctl32 shell32 shlwapi ole32 uuid bcrypt user32 gdi32 advapi32 uxtheme)
