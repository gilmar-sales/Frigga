cmake_minimum_required(VERSION 3.29)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(FRIGGA_VERSION "0.13.0" CACHE STRING "Frigga package version")
set(FRIGGA_SDK_ABI_VERSION "31")
project(Frigga LANGUAGES CXX VERSION ${FRIGGA_VERSION})

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

include(FriggaOptions)

include(FriggaToolchain)      # C++ standard, ccache, compiler workarounds, sanitizers
include(FriggaDependencies)   # FetchContent deps + Frigga::Deps interface target

# Self-contained gameplay SDK (headers, CMake API, runtime template) in build/Sdk.
file(REMOVE_RECURSE
        "${CMAKE_BINARY_DIR}/Resources/modules"
        "${CMAKE_BINARY_DIR}/Resources/Modules"
        "${CMAKE_BINARY_DIR}/Resources/Shaders/Shaders")
include(PackFriggaSdk)

# --- Targets ------------------------------------------------------------------
add_subdirectory(src/Frigga)  # Frigga engine library (Frigga.dll / libFrigga.so)
include(FriggaSdkBinaries)    # engine/dependency archives -> build/Sdk/lib
include(FriggaSdkShipping)    # on-demand engine without profiling -> Sdk/lib/shipping
add_subdirectory(src/Editor)  # FriggaEditorServices + Editor executable

if (FRIGGA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(test)
endif ()

if (FRIGGA_BUILD_BENCHMARKS)
    add_subdirectory(bench)
endif ()

include(FriggaPackaging)
