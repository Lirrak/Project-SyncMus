cmake_minimum_required(VERSION 3.10)
project(SyncMusPCTool CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Define project directories
set(SHARED_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../shared)
set(SHARED_INC_DIR ${SHARED_DIR}/include)
set(SHARED_SRC_DIR ${SHARED_DIR}/src)

# Include directories
include_directories(
    ${SHARED_INC_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

# Search for FFTW3 (single-precision version: fftw3f)
find_package(FFTW3F QUIET)
if(FFTW3F_FOUND)
    message(STATUS "Found FFTW3 Float library via find_package")
    include_directories(${FFTW3F_INCLUDE_DIRS})
    set(FFTW_LIBS ${FFTW3F_LIBRARIES})
    add_definitions(-DUSE_FFTW3)
else()
    # Try manual search for library and headers
    find_library(FFTW3_LIB NAMES fftw3f fftw3f-3 fftw3 libfftw3f-3)
    find_path(FFTW3_INC NAMES fftw3.h)
    if(FFTW3_LIB AND FFTW3_INC)
        message(STATUS "Found FFTW3 Float: ${FFTW3_LIB}")
        include_directories(${FFTW3_INC})
        set(FFTW_LIBS ${FFTW3_LIB})
        add_definitions(-DUSE_FFTW3)
    else()
        message(WARNING "FFTW3 Float not found. Compiling with pure Cooley-Tukey C++ FFT fallback.")
    endif()
endif()

# Shared source files required for fingerprinter
set(SHARED_SOURCES
    ${SHARED_SRC_DIR}/fft.cpp
    ${SHARED_SRC_DIR}/fingerprint.cpp
)

# PC Tool specific source files
set(TOOL_SOURCES
    src/wav_reader.cpp
    src/led_parser.cpp
    src/serializer.cpp
)

# Main Database Compiler Executable
add_executable(pc_tool
    src/main.cpp
    ${TOOL_SOURCES}
    ${SHARED_SOURCES}
)

if(FFTW_LIBS)
    target_link_libraries(pc_tool PRIVATE ${FFTW_LIBS})
endif()

# Enable testing
enable_testing()

# Unit tests executable
add_executable(pc_tool_tests
    tests/test_pc.cpp
    ${TOOL_SOURCES}
    ${SHARED_SOURCES}
)

if(FFTW_LIBS)
    target_link_libraries(pc_tool_tests PRIVATE ${FFTW_LIBS})
endif()

# Real-time Query Matching Executable
add_executable(pc_tool_query
    src/query_tool.cpp
    ${TOOL_SOURCES}
    ${SHARED_SOURCES}
)

if(FFTW_LIBS)
    target_link_libraries(pc_tool_query PRIVATE ${FFTW_LIBS})
endif()

add_test(NAME PCToolTests COMMAND pc_tool_tests)
