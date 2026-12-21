cmake_minimum_required(VERSION 3.25)
project(mp64 VERSION 1.1.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED OFF)
set(CMAKE_CXX_EXTENSIONS OFF)

set(MP64_COMMON_SOURCES
    src/AppHost.cpp
    src/Cartridge.cpp
    src/CIAThread.cpp
    src/Controllers.cpp
    src/Datasette.cpp
    src/DisassembleOutput.cpp
    src/Diskdrive1541.cpp
    src/Drive1541Hw.cpp
    src/frmCIADebug.cpp
    src/m64Screen.cpp
    src/m6502Emulator.cpp
    src/main.cpp
    src/OutputForm.cpp
    src/SaveState.cpp
    src/Sid6581.cpp
    src/SonyHidController.cpp
    src/VicII.cpp
)

set(MP64_LIBS
    comctl32
    comdlg32
    ole32
    shell32
    uuid
    advapi32
    winmm
    d2d1
)

add_executable(mp64 WIN32
    ${MP64_COMMON_SOURCES}
    src/mp64Start.cpp
    res/mp64.rc
    res/mp64.manifest
)

target_include_directories(mp64 PRIVATE src res)
target_compile_definitions(mp64 PRIVATE
    _CRT_SECURE_NO_WARNINGS
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
)
target_compile_options(mp64 PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/std:c++latest /permissive- /utf-8 /W3 /MP>
)
target_link_libraries(mp64 PRIVATE ${MP64_LIBS})

# Headless verification test executable
add_executable(mp64_tests
    ${MP64_COMMON_SOURCES}
    Tests/mp64_tests.cpp
)

target_include_directories(mp64_tests PRIVATE src res)
target_compile_definitions(mp64_tests PRIVATE
    _CRT_SECURE_NO_WARNINGS
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
)
target_compile_options(mp64_tests PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/std:c++latest /permissive- /utf-8 /W3 /MP>
)
target_link_libraries(mp64_tests PRIVATE ${MP64_LIBS})
