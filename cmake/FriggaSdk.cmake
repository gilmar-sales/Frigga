# Shared CMake API for Frigga gameplay modules.
#
# The packaged SDK provides all include files under ${FRIGGA_SDK}/include.
# For engine-source development, FRIGGA_SDK may point at the repository root
# and FRIGGA_BUILD points at the configured Editor build tree.

if(NOT DEFINED FRIGGA_SDK OR FRIGGA_SDK STREQUAL "")
    message(FATAL_ERROR "FRIGGA_SDK must point to a Frigga SDK or source tree")
endif()

set(_FRIGGA_SDK_INCLUDE "${FRIGGA_SDK}/include")
if(NOT EXISTS "${_FRIGGA_SDK_INCLUDE}/Frigga/Module/frigga_module.h")
    message(FATAL_ERROR "Invalid Frigga SDK: ${FRIGGA_SDK}/include/Frigga/Module/frigga_module.h not found")
endif()
if(EXISTS "${FRIGGA_SDK}/FriggaSdkConfig.cmake")
    include("${FRIGGA_SDK}/FriggaSdkConfig.cmake")
endif()
# Deprecated no-op (ABI 7): modules now import Frigga.dll directly, whether they are loaded by
# the Editor or by a published game, so there is no host executable to bind them to.
option(FRIGGA_MODULES_LINK_GAME
       "Deprecated: gameplay modules always link Frigga.dll"
       OFF)
set(FRIGGA_SDK_EXPECTED_ABI_VERSION "31")
if(DEFINED FRIGGA_SDK_ABI_VERSION AND
   NOT FRIGGA_SDK_ABI_VERSION STREQUAL FRIGGA_SDK_EXPECTED_ABI_VERSION)
    message(FATAL_ERROR
            "Incompatible Frigga SDK ABI: expected ${FRIGGA_SDK_EXPECTED_ABI_VERSION}, "
            "got ${FRIGGA_SDK_ABI_VERSION}")
endif()
if(DEFINED FRIGGA_SDK_CXX_STANDARD AND FRIGGA_SDK_CXX_STANDARD LESS 26)
    message(FATAL_ERROR
            "Frigga SDK requires C++26, but the SDK was built with C++${FRIGGA_SDK_CXX_STANDARD}")
endif()
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND
   DEFINED FRIGGA_SDK_BUILD_TYPE AND
   NOT FRIGGA_SDK_BUILD_TYPE STREQUAL "Release")
    message(WARNING
            "The game target is Release, but the Frigga SDK was built as "
            "${FRIGGA_SDK_BUILD_TYPE}; project and module code will still use Release flags.")
endif()

set(_FRIGGA_DEPS_INCLUDE "${_FRIGGA_SDK_INCLUDE}")
if(DEFINED FRIGGA_BUILD AND NOT FRIGGA_BUILD STREQUAL "" AND
   EXISTS "${FRIGGA_BUILD}/_deps/freyr-src/include/Freyr")
    set(_FRIGGA_DEPS_INCLUDE "${FRIGGA_BUILD}/_deps/freyr-src/include")
    set(_FRIGGA_SKIRNIR_INCLUDE "${FRIGGA_BUILD}/_deps/skirnir-src/include")
    set(_FRIGGA_FREYA_INCLUDE "${FRIGGA_BUILD}/_deps/freya-src/include")
    set(_FRIGGA_SIMDJSON_INCLUDE "${FRIGGA_BUILD}/_deps/simdjson-src/include")
else()
    set(_FRIGGA_SKIRNIR_INCLUDE "${_FRIGGA_DEPS_INCLUDE}")
    set(_FRIGGA_FREYA_INCLUDE "${_FRIGGA_DEPS_INCLUDE}")
    set(_FRIGGA_SIMDJSON_INCLUDE "${_FRIGGA_DEPS_INCLUDE}")
endif()

find_package(Threads REQUIRED)
find_package(Vulkan REQUIRED)
include(CMakeParseArguments)

# "development" links the engine as the SDK was built, Freyr profiling included. "shipping" links
# the Release engine without it (the FriggaSdkShipping target of the engine build).
set(FRIGGA_SDK_FLAVOR "development" CACHE STRING "Engine binaries: development or shipping")
set_property(CACHE FRIGGA_SDK_FLAVOR PROPERTY STRINGS development shipping)
if(FRIGGA_SDK_FLAVOR STREQUAL "development")
    set(_FRIGGA_LIB_DIR "${FRIGGA_SDK}/lib")
elseif(FRIGGA_SDK_FLAVOR STREQUAL "shipping")
    set(_FRIGGA_LIB_DIR "${FRIGGA_SDK}/lib/shipping")
    set(_FRIGGA_STAMPS "${FRIGGA_SDK}/engine.stamp" "${_FRIGGA_LIB_DIR}/engine.stamp")
    set(_FRIGGA_HASHES)
    foreach(_stamp IN LISTS _FRIGGA_STAMPS)
        set(_hash "missing:${_stamp}")
        if(EXISTS "${_stamp}")
            file(READ "${_stamp}" _hash)
        endif()
        list(APPEND _FRIGGA_HASHES "${_hash}")
    endforeach()
    list(REMOVE_DUPLICATES _FRIGGA_HASHES)
    list(LENGTH _FRIGGA_HASHES _FRIGGA_HASH_COUNT)
    if(NOT _FRIGGA_HASH_COUNT EQUAL 1)
        message(FATAL_ERROR
                "The shipping SDK flavor is missing or out of date. Build it in the engine tree: "
                "cmake --build <frigga-build> --target FriggaSdkShipping")
    endif()
    set(FRIGGA_SDK_FREYR_PROFILING OFF)
else()
    message(FATAL_ERROR "Unknown FRIGGA_SDK_FLAVOR: ${FRIGGA_SDK_FLAVOR}")
endif()

# Resolve a packaged SDK archive. NAME is the on-disk stem (casing matters for
# Freya/Jolt/SDL3). One Sdk = one build type → unprefixed names only.
function(_frigga_resolve_sdk_library OUT_VAR NAME)
    string(TOLOWER "${NAME}" _lower)
    if(WIN32)
        set(_candidates
                "${_FRIGGA_LIB_DIR}/${NAME}.lib"
                "${_FRIGGA_LIB_DIR}/lib${_lower}.lib"
                "${_FRIGGA_LIB_DIR}/lib${NAME}.a"
                "${_FRIGGA_LIB_DIR}/lib${_lower}.a")
    else()
        set(_candidates "${_FRIGGA_LIB_DIR}/lib${NAME}.a")
    endif()
    set(_found "")
    foreach(_candidate IN LISTS _candidates)
        if(EXISTS "${_candidate}")
            set(_found "${_candidate}")
            break()
        endif()
    endforeach()
    set(${OUT_VAR} "${_found}" PARENT_SCOPE)
endfunction()

# Frigga, Freyr, Freya, Skirnir, simdjson, ImGui and SDL3 all ship as shared libraries
# (X.dll + libX.dll.a on Windows, libX.so/.dylib elsewhere): one copy of their global state.
set(_FRIGGA_ENGINE_FILE "")
set(_FRIGGA_ENGINE_IMPLIB "")
if(WIN32)
    foreach(_candidate IN ITEMS "${_FRIGGA_LIB_DIR}/Frigga.dll" "${_FRIGGA_LIB_DIR}/libFrigga.dll")
        if(EXISTS "${_candidate}")
            set(_FRIGGA_ENGINE_FILE "${_candidate}")
            break()
        endif()
    endforeach()
    foreach(_candidate IN ITEMS "${_FRIGGA_LIB_DIR}/libFrigga.dll.a" "${_FRIGGA_LIB_DIR}/Frigga.lib")
        if(EXISTS "${_candidate}")
            set(_FRIGGA_ENGINE_IMPLIB "${_candidate}")
            break()
        endif()
    endforeach()
    if(NOT _FRIGGA_ENGINE_IMPLIB)
        set(_FRIGGA_ENGINE_FILE "")
    endif()
elseif(APPLE AND EXISTS "${_FRIGGA_LIB_DIR}/libFrigga.dylib")
    set(_FRIGGA_ENGINE_FILE "${_FRIGGA_LIB_DIR}/libFrigga.dylib")
elseif(EXISTS "${_FRIGGA_LIB_DIR}/libFrigga.so")
    set(_FRIGGA_ENGINE_FILE "${_FRIGGA_LIB_DIR}/libFrigga.so")
endif()
if(_FRIGGA_ENGINE_FILE)
    add_library(Frigga::frigga SHARED IMPORTED GLOBAL)
    set(_FRIGGA_INTERFACE_INCLUDES
            "${_FRIGGA_SDK_INCLUDE}"
            "${_FRIGGA_DEPS_INCLUDE}"
            "${_FRIGGA_SKIRNIR_INCLUDE}"
            "${_FRIGGA_FREYA_INCLUDE}"
            "${_FRIGGA_SIMDJSON_INCLUDE}")
    list(REMOVE_DUPLICATES _FRIGGA_INTERFACE_INCLUDES)
    if(_FRIGGA_ENGINE_IMPLIB)
        set_target_properties(Frigga::frigga PROPERTIES IMPORTED_IMPLIB "${_FRIGGA_ENGINE_IMPLIB}")
    endif()
    set_target_properties(Frigga::frigga PROPERTIES
            IMPORTED_LOCATION "${_FRIGGA_ENGINE_FILE}"
            INTERFACE_INCLUDE_DIRECTORIES "${_FRIGGA_INTERFACE_INCLUDES}"
            INTERFACE_COMPILE_FEATURES cxx_std_26)
    # Stems match packaged filenames; target aliases are always lowercase.
    # meshoptimizer/assimp/shaderc_combined are Freya transitive deps required when linking games.
    foreach(_dependency IN ITEMS Freya shaderc_combined meshoptimizer assimp freyr imgui simdjson skirnir Jolt SDL3 perfetto)
        string(TOLOWER "${_dependency}" _dependency_lower)
        # Freya and Skirnir ship as shared libraries (import lib + runtime DLL).
        if(_dependency MATCHES "^(Freya|skirnir|SDL3|freyr|imgui)$")
            if(WIN32 AND EXISTS "${_FRIGGA_LIB_DIR}/lib${_dependency}.dll.a")
                set(_dll_candidates "${_FRIGGA_LIB_DIR}/${_dependency}.dll"
                                    "${_FRIGGA_LIB_DIR}/lib${_dependency}.dll")
                set(_dll_file "")
                foreach(_dll IN LISTS _dll_candidates)
                    if(EXISTS "${_dll}")
                        set(_dll_file "${_dll}")
                        break()
                    endif()
                endforeach()
                add_library("Frigga::${_dependency_lower}" SHARED IMPORTED GLOBAL)
                set_target_properties("Frigga::${_dependency_lower}" PROPERTIES
                        IMPORTED_IMPLIB "${_FRIGGA_LIB_DIR}/lib${_dependency}.dll.a"
                        IMPORTED_LOCATION "${_dll_file}")
                continue()
            elseif(NOT WIN32 AND EXISTS "${_FRIGGA_LIB_DIR}/lib${_dependency}.so")
                add_library("Frigga::${_dependency_lower}" SHARED IMPORTED GLOBAL)
                set_target_properties("Frigga::${_dependency_lower}" PROPERTIES
                        IMPORTED_LOCATION "${_FRIGGA_LIB_DIR}/lib${_dependency}.so")
                continue()
            endif()
        endif()
        _frigga_resolve_sdk_library(_dependency_file "${_dependency}")
        if(_dependency_file)
            add_library("Frigga::${_dependency_lower}" STATIC IMPORTED GLOBAL)
            set_target_properties("Frigga::${_dependency_lower}" PROPERTIES
                    IMPORTED_LOCATION "${_dependency_file}")
        endif()
    endforeach()
    # Static SDL3 does not embed Windows system deps; mirror SDL3::SDL3-static.
    if(TARGET Frigga::sdl3 AND WIN32)
        set_property(TARGET Frigga::sdl3 APPEND PROPERTY INTERFACE_LINK_LIBRARIES
                m kernel32 user32 gdi32 winmm imm32 ole32 oleaut32 version uuid
                advapi32 setupapi shell32 dinput8 cfgmgr32)
    endif()
    set(_FRIGGA_ENGINE_LIBS)
    foreach(_dependency IN ITEMS freya shaderc_combined meshoptimizer assimp freyr perfetto imgui skirnir simdjson jolt sdl3)
        if(TARGET "Frigga::${_dependency}")
            list(APPEND _FRIGGA_ENGINE_LIBS "Frigga::${_dependency}")
        endif()
    endforeach()
    set(_FRIGGA_INTERFACE_DEFINITIONS)
    if(FRIGGA_SDK_FREYR_PROFILING)
        list(APPEND _FRIGGA_INTERFACE_DEFINITIONS FREYR_PROFILING=1)
    endif()
    if(_FRIGGA_INTERFACE_DEFINITIONS)
        set_property(TARGET Frigga::frigga APPEND PROPERTY
                INTERFACE_COMPILE_DEFINITIONS ${_FRIGGA_INTERFACE_DEFINITIONS})
    endif()
    set(_FRIGGA_EXTRA_LIBS)
    if(TARGET Frigga::perfetto AND WIN32)
        list(APPEND _FRIGGA_EXTRA_LIBS ws2_32)
    endif()
    # Assimp is built with ASSIMP_BUILD_ZLIB; pack zlibstatic into Sdk/lib.
    # Prefer that over a system ZLIB so MinGW game configures need no extra deps.
    find_package(ZLIB QUIET)
    if(NOT TARGET ZLIB::ZLIB)
        foreach(_zlib_stem IN ITEMS zlibstatic zlib z)
            _frigga_resolve_sdk_library(_FRIGGA_ZLIB_FILE "${_zlib_stem}")
            if(_FRIGGA_ZLIB_FILE)
                add_library(ZLIB::ZLIB STATIC IMPORTED GLOBAL)
                set_target_properties(ZLIB::ZLIB PROPERTIES
                        IMPORTED_LOCATION "${_FRIGGA_ZLIB_FILE}")
                break()
            endif()
        endforeach()
    endif()
    if(NOT TARGET ZLIB::ZLIB)
        find_package(ZLIB REQUIRED)
    endif()
    target_link_libraries(Frigga::frigga INTERFACE
            ${_FRIGGA_ENGINE_LIBS}
            ${_FRIGGA_EXTRA_LIBS}
            ZLIB::ZLIB
            Vulkan::Vulkan
            ${CMAKE_DL_LIBS}
            Threads::Threads
            $<$<CXX_COMPILER_ID:GNU>:stdc++exp>)
    if(WIN32)
        set_property(TARGET Frigga::frigga APPEND PROPERTY
                INTERFACE_LINK_LIBRARIES dbghelp)
    endif()
endif()

function(frigga_add_game TARGET)
    set(options)
    set(oneValueArgs NAME DISPLAY_NAME PUBLISHER COPYRIGHT VERSION IDENTIFIER
                     ICON_WINDOWS ICON_LINUX ICON_MACOS)
    cmake_parse_arguments(FRIGGA_GAME "${options}" "${oneValueArgs}" "" ${ARGN})

    if(NOT TARGET Frigga::frigga)
        message(FATAL_ERROR "Frigga engine libraries were not found in ${FRIGGA_SDK}/lib")
    endif()
    if(NOT FRIGGA_GAME_NAME)
        set(FRIGGA_GAME_NAME "${TARGET}")
    endif()
    if(NOT FRIGGA_GAME_DISPLAY_NAME)
        set(FRIGGA_GAME_DISPLAY_NAME "${FRIGGA_GAME_NAME}")
    endif()
    if(NOT FRIGGA_GAME_VERSION)
        set(FRIGGA_GAME_VERSION "1.0.0")
    endif()
    if(NOT FRIGGA_GAME_PUBLISHER)
        set(FRIGGA_GAME_PUBLISHER "Frigga")
    endif()
    if(NOT FRIGGA_GAME_COPYRIGHT)
        set(FRIGGA_GAME_COPYRIGHT "Copyright (C) ${FRIGGA_GAME_PUBLISHER}")
    endif()
    if(NOT FRIGGA_GAME_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
        message(FATAL_ERROR
                "Frigga game version must contain numeric components only: ${FRIGGA_GAME_VERSION}")
    endif()
    if(NOT FRIGGA_GAME_IDENTIFIER)
        set(FRIGGA_GAME_IDENTIFIER "com.frigga.${TARGET}")
    endif()
    foreach(_icon IN ITEMS ICON_WINDOWS ICON_LINUX ICON_MACOS)
        if(FRIGGA_GAME_${_icon} AND NOT EXISTS "${FRIGGA_GAME_${_icon}}")
            message(FATAL_ERROR "Frigga ${_icon} was not found: ${FRIGGA_GAME_${_icon}}")
        endif()
    endforeach()

    file(GLOB _FRIGGA_RUNTIME_SOURCES CONFIGURE_DEPENDS
            "${FRIGGA_SDK}/Runtime/*.cpp"
            "${FRIGGA_SDK}/Runtime/*.hpp")
    if(NOT _FRIGGA_RUNTIME_SOURCES)
        message(FATAL_ERROR "Frigga Runtime sources were not found in ${FRIGGA_SDK}/Runtime")
    endif()

    add_executable(${TARGET} ${_FRIGGA_RUNTIME_SOURCES})
    target_compile_features(${TARGET} PRIVATE cxx_std_26)
    target_compile_definitions(${TARGET} PRIVATE FRI_PROJECT_RUNTIME)
    # MinGW GCC 16+: avoid strong stdexcept copy ctors vs libstdc++.a (PR 125151).
    if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_definitions(${TARGET} PRIVATE __cpp_lib_constexpr_exceptions=0)
        # Win64 stack is only 16-byte aligned; avoid aligned AVX moves faulting (GCC PR 54412).
        target_compile_options(${TARGET} PRIVATE -Wa,-muse-unaligned-vector-move)
    endif()
    if(MSVC)
        target_compile_options(${TARGET} PRIVATE /std:c++latest /experimental:reflection)
        target_compile_options(${TARGET} PRIVATE "/FI${FRIGGA_SDK}/include/Frigga/Macro.hpp")
    else()
        target_compile_options(${TARGET} PRIVATE
                -std=gnu++26 -freflection
                -include "${FRIGGA_SDK}/include/Frigga/Macro.hpp")
    endif()
    target_include_directories(${TARGET} PRIVATE
            "${FRIGGA_SDK}/Runtime"
            "${_FRIGGA_SDK_INCLUDE}")
    target_link_libraries(${TARGET} PRIVATE Frigga::frigga)
    if(MINGW AND FRIGGA_SDK_RUNTIME_DLLS)
        add_custom_command(TARGET ${TARGET} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${FRIGGA_SDK_RUNTIME_DLLS} "$<TARGET_RUNTIME_DLLS:${TARGET}>"
                "$<TARGET_FILE_DIR:${TARGET}>"
                COMMAND_EXPAND_LISTS VERBATIM)
    endif()
    # Keep the Windows diagnostics dependency explicit on the game host.
    # This also protects SDK consumers if an older packaged Frigga target
    # interface omits the dependency.
    if(WIN32)
        target_link_libraries(${TARGET} PRIVATE dbghelp)
        set_property(TARGET ${TARGET} PROPERTY WIN32_EXECUTABLE "$<CONFIG:Release>")
    endif()
    # Gameplay modules import Frigga.dll, so the game executable exports nothing to them.
    set_target_properties(${TARGET} PROPERTIES OUTPUT_NAME "${FRIGGA_GAME_NAME}")

    if(UNIX AND NOT APPLE)
        if(CMAKE_BUILD_TYPE STREQUAL "Release")
            target_link_options(${TARGET} PRIVATE -Wl,--strip-debug)
        endif()
    elseif(APPLE)
        set_target_properties(${TARGET} PROPERTIES MACOSX_BUNDLE TRUE)
    endif()

    if(WIN32)
        string(REPLACE "." "," _version_commas "${FRIGGA_GAME_VERSION}")
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_version.rc"
"#include <windows.h>
1 VERSIONINFO
FILEVERSION ${_version_commas},0
PRODUCTVERSION ${_version_commas},0
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS 0x40004L
FILETYPE 0x1L
{
  BLOCK \"StringFileInfo\"
  {
    BLOCK \"040904B0\"
    {
      VALUE \"CompanyName\", \"${FRIGGA_GAME_PUBLISHER}\"
      VALUE \"FileDescription\", \"${FRIGGA_GAME_DISPLAY_NAME}\"
      VALUE \"FileVersion\", \"${FRIGGA_GAME_VERSION}\"
      VALUE \"InternalName\", \"${FRIGGA_GAME_NAME}\"
      VALUE \"LegalCopyright\", \"${FRIGGA_GAME_COPYRIGHT}\"
      VALUE \"OriginalFilename\", \"${FRIGGA_GAME_NAME}.exe\"
      VALUE \"ProductName\", \"${FRIGGA_GAME_DISPLAY_NAME}\"
      VALUE \"ProductVersion\", \"${FRIGGA_GAME_VERSION}\"
    }
  }
  BLOCK \"VarFileInfo\"
  {
    VALUE \"Translation\", 0x0409, 1200
  }
}
")
        if(FRIGGA_GAME_ICON_WINDOWS AND EXISTS "${FRIGGA_GAME_ICON_WINDOWS}")
            file(APPEND "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_version.rc"
                 "IDI_ICON1 ICON DISCARDABLE \"${FRIGGA_GAME_ICON_WINDOWS}\"\n")
        endif()
        target_sources(${TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_version.rc")
    endif()

    if(UNIX AND NOT APPLE)
        set(_desktop "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}.desktop")
        file(WRITE "${_desktop}"
"[Desktop Entry]
Type=Application
Name=${FRIGGA_GAME_DISPLAY_NAME}
Comment=${FRIGGA_GAME_DISPLAY_NAME}
Exec=${FRIGGA_GAME_NAME}
Icon=${FRIGGA_GAME_IDENTIFIER}
Categories=Game;
Terminal=false
")
        set(_metainfo "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}.metainfo.xml")
        file(WRITE "${_metainfo}"
"<?xml version=\"1.0\" encoding=\"UTF-8\"?>
<component type=\"desktop-application\">
  <id>${FRIGGA_GAME_IDENTIFIER}</id>
  <name>${FRIGGA_GAME_DISPLAY_NAME}</name>
  <summary>${FRIGGA_GAME_DISPLAY_NAME}</summary>
  <metadata_license>MIT</metadata_license>
  <provides><binary>${FRIGGA_GAME_NAME}</binary></provides>
  <releases><release version=\"${FRIGGA_GAME_VERSION}\"/></releases>
</component>
")
        install(FILES "${_desktop}" DESTINATION share/applications)
        install(FILES "${_metainfo}" DESTINATION share/metainfo)
        if(FRIGGA_GAME_ICON_LINUX AND EXISTS "${FRIGGA_GAME_ICON_LINUX}")
            install(FILES "${FRIGGA_GAME_ICON_LINUX}"
                    DESTINATION share/icons/hicolor/128x128/apps
                    RENAME "${FRIGGA_GAME_IDENTIFIER}.png")
        endif()
    endif()

    if(APPLE)
        set(_plist "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}-Info.plist")
        file(WRITE "${_plist}"
"<?xml version=\"1.0\" encoding=\"UTF-8\"?>
<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">
<plist version=\"1.0\"><dict>
<key>CFBundleDisplayName</key><string>${FRIGGA_GAME_DISPLAY_NAME}</string>
<key>CFBundleExecutable</key><string>${FRIGGA_GAME_NAME}</string>
<key>CFBundleIdentifier</key><string>${FRIGGA_GAME_IDENTIFIER}</string>
<key>CFBundleName</key><string>${FRIGGA_GAME_NAME}</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>${FRIGGA_GAME_VERSION}</string>
<key>CFBundleVersion</key><string>${FRIGGA_GAME_VERSION}</string>
<key>NSHumanReadableCopyright</key><string>${FRIGGA_GAME_COPYRIGHT}</string>
</dict></plist>
")
        set_target_properties(${TARGET} PROPERTIES
                MACOSX_BUNDLE_INFO_PLIST "${_plist}"
                MACOSX_BUNDLE_BUNDLE_NAME "${FRIGGA_GAME_NAME}")
        if(FRIGGA_GAME_ICON_MACOS)
            get_filename_component(_icon_name "${FRIGGA_GAME_ICON_MACOS}" NAME)
            set_target_properties(${TARGET} PROPERTIES
                    MACOSX_BUNDLE_ICON_FILE "${_icon_name}")
            if(EXISTS "${FRIGGA_GAME_ICON_MACOS}")
                set_source_files_properties("${FRIGGA_GAME_ICON_MACOS}"
                        PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
                target_sources(${TARGET} PRIVATE "${FRIGGA_GAME_ICON_MACOS}")
            endif()
        endif()
    endif()

    set(FRIGGA_GAME_TARGET "${TARGET}" PARENT_SCOPE)
endfunction()

# Shared C++26 / include / link settings for anything compiled against the SDK
# (gameplay modules and module unit-test executables).
function(_frigga_configure_sdk_target TARGET)
    target_compile_features(${TARGET} PRIVATE cxx_std_26)
    if(NOT TARGET Frigga::frigga)
        message(FATAL_ERROR "Frigga.dll / import library not found in ${FRIGGA_SDK}/lib")
    endif()
    target_link_libraries(${TARGET} PRIVATE Frigga::frigga Threads::Threads)
    # FREYR_PROFILING is also an INTERFACE definition of Frigga::frigga; keep it explicit so
    # FREYR_TRACE / WithLabel child scopes never compile out as no-ops.
    if(FRIGGA_SDK_FREYR_PROFILING)
        target_compile_definitions(${TARGET} PRIVATE FREYR_PROFILING=1)
    endif()
    # MinGW GCC 16+: avoid strong stdexcept copy ctors vs libstdc++.a (PR 125151).
    if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_definitions(${TARGET} PRIVATE __cpp_lib_constexpr_exceptions=0)
        # Win64 stack is only 16-byte aligned; avoid aligned AVX moves faulting (GCC PR 54412).
        target_compile_options(${TARGET} PRIVATE -Wa,-muse-unaligned-vector-move)
    endif()
    if(MSVC)
        target_compile_options(${TARGET} PRIVATE /std:c++latest /experimental:reflection)
    else()
        target_compile_options(${TARGET} PRIVATE -std=gnu++26 -freflection)
    endif()
    target_include_directories(${TARGET} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
            # Headers shared by the whole project, such as the generated AudioEvents.hpp.
            "${CMAKE_SOURCE_DIR}/include"
            "${_FRIGGA_SDK_INCLUDE}"
            "${_FRIGGA_DEPS_INCLUDE}"
            "${_FRIGGA_SKIRNIR_INCLUDE}"
            "${_FRIGGA_FREYA_INCLUDE}"
            "${_FRIGGA_SIMDJSON_INCLUDE}")
    if(UNIX AND NOT APPLE)
        # Frigga symbols resolve against libFrigga.so; --allow-shlib-undefined only covers the
        # transitive static-lib leftovers of the shared dependencies.
        target_link_options(${TARGET} PRIVATE -Wl,--allow-shlib-undefined)
    endif()
    set_target_properties(${TARGET} PROPERTIES
            CXX_STANDARD 26
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS ON)
endfunction()

function(frigga_add_module TARGET)
    add_library(${TARGET} SHARED ${ARGN})
    target_compile_definitions(${TARGET} PRIVATE FRI_MODULE_EXPORTS)
    # Modules import Frigga.dll and its sibling DLLs (Freyr, ImGui, simdjson, Freya, Skirnir, SDL3)
    # directly, from the Editor and from published games alike (no host executable to bind to).
    _frigga_configure_sdk_target(${TARGET})

    target_precompile_headers(${TARGET} PRIVATE
            <cstdint>
            <type_traits>
            "${FRIGGA_SDK}/include/Frigga/Module/FriPluginSdk.hpp")

    set_target_properties(${TARGET} PROPERTIES
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
            ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    if(WIN32)
        set_target_properties(${TARGET} PROPERTIES PREFIX "" IMPORT_PREFIX "")
    endif()

    # Remember the module's sources so frigga_add_module_tests() can recompile the same logic
    # (minus the FRI_MODULE entry point) into a standalone test executable.
    set(_module_sources)
    foreach(_source IN LISTS ARGN)
        if(_source MATCHES "\\.(c|cc|cpp|cxx)$")
            cmake_path(ABSOLUTE_PATH _source BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                       NORMALIZE OUTPUT_VARIABLE _absolute)
            list(APPEND _module_sources "${_absolute}")
        endif()
    endforeach()
    set_property(TARGET ${TARGET} PROPERTY FRIGGA_MODULE_SOURCES "${_module_sources}")
    set_property(TARGET ${TARGET} PROPERTY FRIGGA_MODULE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
endfunction()

option(FRIGGA_BUILD_MODULE_TESTS "Build unit tests declared with frigga_add_module_tests()" ON)

# Make GoogleTest available once per configure: an installed package first, FetchContent otherwise.
macro(_frigga_ensure_gtest)
    if(NOT TARGET GTest::gtest_main)
        find_package(GTest QUIET)
    endif()
    if(NOT TARGET GTest::gtest_main)
        include(FetchContent)
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        FetchContent_Declare(googletest
                URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz)
        FetchContent_MakeAvailable(googletest)
    endif()
endmacro()

# frigga_add_module_tests(<module target>
#     [NAME <test target>]        default: <module>_tests
#     [TESTS_DIR <dir>]           default: ${CMAKE_CURRENT_SOURCE_DIR}/tests
#     [SOURCES <extra .cpp>...]
#     [LINK <libs>...]
#     [HEADER_ONLY])
#
# Builds <module>_tests from tests/**/*Spec.cpp plus the module's own sources (every .cpp passed
# to frigga_add_module() that does not contain the FRI_MODULE entry point), links GoogleTest and
# registers the suite with CTest. HEADER_ONLY skips the module sources (the tests only include
# headers, so the module's heavy dependencies need not be linked). The module's include
# directories and compile definitions are inherited either way. See Frigga/Testing/Testing.hpp for the ECS test helpers.
function(frigga_add_module_tests MODULE)
    cmake_parse_arguments(FMT "HEADER_ONLY" "NAME;TESTS_DIR" "SOURCES;LINK" ${ARGN})
    if(NOT FRIGGA_BUILD_MODULE_TESTS)
        return()
    endif()
    if(NOT TARGET ${MODULE})
        message(FATAL_ERROR "frigga_add_module_tests: unknown module target '${MODULE}'")
    endif()
    if(NOT FMT_NAME)
        set(FMT_NAME "${MODULE}_tests")
    endif()
    if(NOT FMT_TESTS_DIR)
        set(FMT_TESTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    endif()

    file(GLOB_RECURSE _test_sources CONFIGURE_DEPENDS "${FMT_TESTS_DIR}/*Spec.cpp")
    list(APPEND _test_sources ${FMT_SOURCES})
    if(NOT _test_sources)
        message(STATUS "Frigga: no *Spec.cpp under ${FMT_TESTS_DIR}; skipping ${FMT_NAME}")
        return()
    endif()

    get_target_property(_module_sources ${MODULE} FRIGGA_MODULE_SOURCES)
    set(_logic_sources)
    foreach(_source IN LISTS _module_sources)
        if(FMT_HEADER_ONLY)
            break()
        endif()
        if(EXISTS "${_source}")
            file(READ "${_source}" _content)
            if(_content MATCHES "FRI_MODULE[ \t]*\\(")
                continue()
            endif()
            list(APPEND _logic_sources "${_source}")
        endif()
    endforeach()

    _frigga_ensure_gtest()

    add_executable(${FMT_NAME} ${_test_sources} ${_logic_sources})
    _frigga_configure_sdk_target(${FMT_NAME})
    get_target_property(_module_dir ${MODULE} FRIGGA_MODULE_SOURCE_DIR)
    target_include_directories(${FMT_NAME} PRIVATE
            "${_module_dir}/include" "${_module_dir}/src" "${FMT_TESTS_DIR}")
    target_include_directories(${FMT_NAME} PRIVATE
            "$<TARGET_PROPERTY:${MODULE},INCLUDE_DIRECTORIES>")
    target_compile_definitions(${FMT_NAME} PRIVATE
            "$<TARGET_PROPERTY:${MODULE},COMPILE_DEFINITIONS>")
    target_link_libraries(${FMT_NAME} PRIVATE GTest::gtest_main ${FMT_LINK})
    set_target_properties(${FMT_NAME} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    if(MINGW AND FRIGGA_SDK_RUNTIME_DLLS)
        add_custom_command(TARGET ${FMT_NAME} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${FRIGGA_SDK_RUNTIME_DLLS} "$<TARGET_RUNTIME_DLLS:${FMT_NAME}>"
                "$<TARGET_FILE_DIR:${FMT_NAME}>"
                COMMAND_EXPAND_LISTS VERBATIM)
    endif()

    enable_testing()
    include(GoogleTest)
    # PRE_TEST: the executable needs its DLLs next to it, so don't run it during the build.
    gtest_discover_tests(${FMT_NAME} DISCOVERY_MODE PRE_TEST)
endfunction()

function(frigga_install_game GAME_TARGET GAME_NAME)
    set(_runtime_excludes)
    if(TARGET "${GAME_TARGET}")
        if(UNIX AND NOT APPLE)
            # Published layout is flat: the executable loads libFrigga.so & co. from its own folder.
            set_target_properties("${GAME_TARGET}" PROPERTIES
                    INSTALL_RPATH "$ORIGIN"
                    BUILD_WITH_INSTALL_RPATH FALSE)
        endif()
        install(TARGETS "${GAME_TARGET}"
                RUNTIME DESTINATION .
                BUNDLE DESTINATION .
                LIBRARY DESTINATION .)
        # Frigga, Freya and Skirnir ship as shared libraries: the published game loads Frigga.dll /
        # Freya.dll / skirnir.dll from its own folder (only the ones that are DLLs in this SDK).
        set(_frigga_shared_runtime)
        foreach(_shared_dep IN ITEMS Frigga::frigga Frigga::freyr Frigga::imgui Frigga::freya Frigga::skirnir Frigga::sdl3)
            if(TARGET "${_shared_dep}")
                get_target_property(_dep_type "${_shared_dep}" TYPE)
                if(_dep_type STREQUAL "SHARED_LIBRARY")
                    list(APPEND _frigga_shared_runtime "${_shared_dep}")
                    get_target_property(_location "${_shared_dep}" IMPORTED_LOCATION)
                    get_filename_component(_name "${_location}" NAME)
                    list(APPEND _runtime_excludes PATTERN "${_name}" EXCLUDE)
                endif()
            endif()
        endforeach()
        if(_frigga_shared_runtime AND UNIX AND NOT APPLE)
            # ELF: the SDK holds plain copies (no soname symlinks), so install each file under the
            # name other libraries NEED (libSDL3.so -> libSDL3.so.0) and make every library look
            # for its siblings in its own folder instead of the engine's build tree.
            set(_frigga_installed_libs)
            foreach(_shared_dep IN LISTS _frigga_shared_runtime)
                get_target_property(_location "${_shared_dep}" IMPORTED_LOCATION)
                get_filename_component(_name "${_location}" NAME)
                if(_name STREQUAL "libSDL3.so")
                    set(_name "libSDL3.so.0")
                endif()
                install(FILES "${_location}" DESTINATION . RENAME "${_name}")
                list(APPEND _frigga_installed_libs "${_name}")
            endforeach()
            install(CODE "
                foreach(_lib ${_frigga_installed_libs})
                    set(_file \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/\${_lib}\")
                    unset(_old)
                    file(READ_ELF \"\${_file}\" RUNPATH _old)
                    if(_old)
                        list(JOIN _old \":\" _old)
                        file(RPATH_CHANGE FILE \"\${_file}\" OLD_RPATH \"\${_old}\"
                             NEW_RPATH \"\$ORIGIN\")
                    endif()
                endforeach()
            ")
        elseif(_frigga_shared_runtime)
            install(IMPORTED_RUNTIME_ARTIFACTS ${_frigga_shared_runtime}
                    RUNTIME DESTINATION .
                    LIBRARY DESTINATION .)
        endif()
        if(FRIGGA_SDK_RUNTIME_DLLS)
            install(FILES ${FRIGGA_SDK_RUNTIME_DLLS} DESTINATION .)
            foreach(_dll IN LISTS FRIGGA_SDK_RUNTIME_DLLS)
                get_filename_component(_name "${_dll}" NAME)
                list(APPEND _runtime_excludes PATTERN "${_name}" EXCLUDE)
            endforeach()
        endif()
        if(EXISTS "${FRIGGA_SDK}/Resources")
            install(DIRECTORY "${FRIGGA_SDK}/Resources/" DESTINATION Resources
                    PATTERN "Modules" EXCLUDE
                    PATTERN "modules" EXCLUDE
                    PATTERN "ProjectTemplate" EXCLUDE
                    PATTERN "Shaders" EXCLUDE
                    PATTERN "OpenSans.ttf" EXCLUDE
                    PATTERN "CarbonIcons.ttf" EXCLUDE)
            if(EXISTS "${FRIGGA_SDK}/Resources/Shaders")
                file(GLOB _frigga_shader_directories
                     LIST_DIRECTORIES true
                     "${FRIGGA_SDK}/Resources/Shaders/*")
                foreach(_frigga_shader_directory IN LISTS _frigga_shader_directories)
                    get_filename_component(_frigga_shader_name
                                           "${_frigga_shader_directory}" NAME)
                    if(IS_DIRECTORY "${_frigga_shader_directory}" AND
                       NOT _frigga_shader_name STREQUAL "Shaders")
                        install(DIRECTORY "${_frigga_shader_directory}/"
                                DESTINATION "Resources/Shaders/${_frigga_shader_name}")
                    endif()
                endforeach()
            endif()
            foreach(_frigga_font IN ITEMS OpenSans.ttf CarbonIcons.ttf)
                if(EXISTS "${FRIGGA_SDK}/Resources/Fonts/${_frigga_font}")
                    install(FILES "${FRIGGA_SDK}/Resources/Fonts/${_frigga_font}"
                            DESTINATION Resources/Fonts)
                endif()
            endforeach()
        endif()
    elseif(EXISTS "${GAME_TARGET}")
        get_filename_component(_frigga_runtime_dir "${GAME_TARGET}" DIRECTORY)
        if(NOT EXISTS "${_frigga_runtime_dir}/Resources")
            message(FATAL_ERROR "Frigga Runtime resources not found beside ${GAME_TARGET}")
        endif()
        install(PROGRAMS "${GAME_TARGET}"
                DESTINATION .
                RENAME "${GAME_NAME}${CMAKE_EXECUTABLE_SUFFIX}")
        install(DIRECTORY "${_frigga_runtime_dir}/Resources/" DESTINATION Resources)
    else()
        message(FATAL_ERROR "Frigga game target or executable not found: ${GAME_TARGET}")
    endif()

    install(DIRECTORY "${CMAKE_SOURCE_DIR}/Resources/"
            DESTINATION Resources
            PATTERN "Modules" EXCLUDE
            PATTERN "modules" EXCLUDE
            PATTERN "ProjectTemplate" EXCLUDE
            PATTERN "Scenes" EXCLUDE
            PATTERN "*.vert" EXCLUDE
            PATTERN "*.frag" EXCLUDE
            PATTERN "*.comp" EXCLUDE
            PATTERN "*.inc" EXCLUDE)

    foreach(_project_file IN ITEMS frigga.project input.json graphics.json ecs.json)
        if(EXISTS "${CMAKE_SOURCE_DIR}/${_project_file}")
            install(FILES "${CMAKE_SOURCE_DIR}/${_project_file}" DESTINATION .)
        endif()
    endforeach()
    if(EXISTS "${CMAKE_SOURCE_DIR}/Scenes")
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/Scenes/"
                DESTINATION Scenes)
    elseif(EXISTS "${CMAKE_SOURCE_DIR}/Resources/Scenes")
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/Resources/Scenes/"
                DESTINATION Scenes)
    elseif(EXISTS "${CMAKE_SOURCE_DIR}/scenes")
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/scenes/"
                DESTINATION Scenes)
    endif()

    # Gameplay modules are emitted under the project build/ directory. Install
    # only canonical shared-library artifacts under Modules;
    # hot-reload copies (for example libgameplay.so.reload-*) must never ship.
    install(DIRECTORY "${CMAKE_BINARY_DIR}/"
            DESTINATION Modules
            FILES_MATCHING
            PATTERN "CMakeFiles" EXCLUDE
            PATTERN "_deps" EXCLUDE
            PATTERN "Sdk" EXCLUDE
            PATTERN "Resources" EXCLUDE
            PATTERN "Modules" EXCLUDE
            PATTERN "modules" EXCLUDE
            PATTERN "Testing" EXCLUDE
            ${_runtime_excludes}
            REGEX ".*\\.(so|dll|dylib)$")
endfunction()
