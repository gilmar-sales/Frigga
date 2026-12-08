cmake_minimum_required(VERSION 3.29)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(FRIGGA_VERSION "0.12.0" CACHE STRING "Frigga package version")
set(FRIGGA_SDK_ABI_VERSION "2" CACHE STRING "Frigga gameplay SDK ABI version")
project(Frigga LANGUAGES CXX VERSION ${FRIGGA_VERSION})

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

include(FriggaOptions)

if (FRIGGA_PLATFORM_CONTRACT_ONLY)
    if (NOT APPLE)
        message(FATAL_ERROR "FRIGGA_PLATFORM_CONTRACT_ONLY is intended for macOS validation")
    endif ()
    message(STATUS "Frigga macOS platform contract validated")
    return()
endif ()

include(FriggaToolchain)      # C++ standard, ccache, compiler workarounds, sanitizers
include(FriggaDependencies)   # FetchContent deps + Frigga::Deps interface target

# Self-contained gameplay SDK (headers, CMake API, runtime template) in build/Sdk.
file(REMOVE_RECURSE
        "${CMAKE_BINARY_DIR}/Resources/modules"
        "${CMAKE_BINARY_DIR}/Resources/Modules"
        "${CMAKE_BINARY_DIR}/Resources/Shaders/Shaders")
include(PackFriggaSdk)

# --- Targets ------------------------------------------------------------------
add_subdirectory(src/Frigga)  # Frigga engine library (libfrigga.a)
include(FriggaSdkBinaries)    # engine/dependency archives -> build/Sdk/lib
add_subdirectory(src/Editor)  # FriggaEditorServices + Editor executable

if (FRIGGA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(test)
endif ()

if (FRIGGA_BUILD_BENCHMARKS)
    add_subdirectory(bench)
endif ()

include(FriggaPackaging)
