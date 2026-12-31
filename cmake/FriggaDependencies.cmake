# Third-party dependencies (FetchContent) and the FriggaDeps interface target
# shared by every engine module.
#
# Pinned tags live here; the README's version list can lag behind it.

include(FetchContent)

# In a Debug build, CPU-heavy dependencies (physics, ECS, renderer, UI) run at -O0 and become
# unusable for the editor. When this is ON, those dependencies are compiled with optimization
# plus debug info (RelWithDebInfo-style flags) while Frigga itself stays at -O0 for debugging.
# Assertions and debug CRT are unchanged. Single-config generators only (Ninja, Makefiles, MinGW).
option(FRIGGA_OPTIMIZE_DEPS_IN_DEBUG "Build heavy dependencies with -O2 -g in Debug builds" ON)

# Fetches a dependency; in Debug (when FRIGGA_OPTIMIZE_DEPS_IN_DEBUG is ON) the Debug flags are
# overridden for the duration of the call only, so the dependency's subdirectory inherits them
# and nothing after the call (Frigga, Editor, tests) is affected.
macro(frigga_fetch_optimized name)
    if (FRIGGA_OPTIMIZE_DEPS_IN_DEBUG AND CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(_frigga_saved_cxx_debug "${CMAKE_CXX_FLAGS_DEBUG}")
        set(_frigga_saved_c_debug "${CMAKE_C_FLAGS_DEBUG}")
        if (MSVC)
            # Keep /MDd and /Zi; /RTC1 is incompatible with optimization, so it is dropped.
            set(CMAKE_CXX_FLAGS_DEBUG "/MDd /Zi /O2 /Ob1")
            set(CMAKE_C_FLAGS_DEBUG "/MDd /Zi /O2 /Ob1")
        else ()
            set(CMAKE_CXX_FLAGS_DEBUG "-g -O2")
            set(CMAKE_C_FLAGS_DEBUG "-g -O2")
        endif ()
        FetchContent_MakeAvailable(${name})
        set(CMAKE_CXX_FLAGS_DEBUG "${_frigga_saved_cxx_debug}")
        set(CMAKE_C_FLAGS_DEBUG "${_frigga_saved_c_debug}")
        unset(_frigga_saved_cxx_debug)
        unset(_frigga_saved_c_debug)
    else ()
        FetchContent_MakeAvailable(${name})
    endif ()
endmacro()

# Frigga is a shared library that embeds Freyr, simdjson and ImGui (see src/Frigga/CMakeLists.txt):
# on ELF platforms every static dependency must be position independent. Must precede FetchContent.
if (NOT WIN32)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif ()

set(CMAKE_DEBUG_POSTFIX "" CACHE STRING "Frigga SDK uses unprefixed library names" FORCE)
set(ASSIMP_INJECT_DEBUG_POSTFIX OFF CACHE BOOL "" FORCE)

find_package(Vulkan REQUIRED)

set(FRIGGA_SKIRNIR_TAG "v0.27.0")
set(FRIGGA_FREYR_TAG "v0.52.0")
set(FRIGGA_FREYA_TAG "v0.102.0")
set(FRIGGA_SDK_DEPS
    "Skirnir=${FRIGGA_SKIRNIR_TAG};Freyr=${FRIGGA_FREYR_TAG};Freya=${FRIGGA_FREYA_TAG}")

# SDL is fetched by Freya. A static SDL inside Freya.dll and another in the Editor are two
# separate copies of its global state (the window is created by one, queried by the other),
# so SDL is a shared library too, shared by Freya, the Editor and the gameplay modules.
set(SDL_SHARED ON CACHE BOOL "Build SDL3 as a shared library" FORCE)
set(SDL_STATIC OFF CACHE BOOL "Do not build the static SDL3 library" FORCE)

# One Skirnir instance per process: Freya.dll, Editor and gameplay modules must share
# the DI/service state, so Skirnir is a DLL too. Set before it is declared, because
# Freya's own "follow Freya" default only applies when this is still undefined.
set(SKIRNIR_BUILD_SHARED ON CACHE BOOL "Build Skirnir as a shared library" FORCE)
FetchContent_Declare(
        skirnir
        GIT_REPOSITORY "https://github.com/gilmar-sales/Skirnir.git"
        GIT_TAG "${FRIGGA_SKIRNIR_TAG}"
        GIT_SHALLOW TRUE
        OVERRIDE_FIND_PACKAGE TRUE
)
# simdjson (fetched by Skirnir) stays static: under MinGW its code carries no dllexport, so a
# shared build would re-export the std:: instantiations of its objects and clash with every
# importer's libstdc++. Its state is internal tables only, so each binary may own a copy.
FetchContent_MakeAvailable(skirnir)

FetchContent_Declare(
        freyr
        GIT_REPOSITORY "https://github.com/gilmar-sales/Freyr.git"
        GIT_TAG "${FRIGGA_FREYR_TAG}"
        GIT_SHALLOW TRUE
)
# Freyr's ECS registries (component ids, pipelines) are process-global: one shared copy for
# Frigga.dll, the Editor and every gameplay module.
set(FREYR_BUILD_SHARED ON CACHE BOOL "Build Freyr as a shared library" FORCE)
set(FREYR_PROFILING ${FRIGGA_PROFILING} CACHE BOOL "Enables Freyr Perfetto profiling" FORCE)
frigga_fetch_optimized(freyr)
if (MINGW)
    target_link_options(freyr PRIVATE -Wl,--exclude-libs,ALL)
endif ()

FetchContent_Declare(
        freya
        GIT_REPOSITORY "https://github.com/gilmar-sales/Freya.git"
        GIT_TAG "${FRIGGA_FREYA_TAG}"
        GIT_SHALLOW TRUE
)

frigga_fetch_optimized(freya)
if (MINGW)
    # Freya forces static runtimes on both DLLs. Assimp also propagates -Bstatic
    # to Freya through its link interface. Keep the remaining dependency flags.
    foreach (_target IN ITEMS Freya skirnir)
        get_target_property(_options ${_target} LINK_OPTIONS)
        list(REMOVE_ITEM _options -static-libgcc -static-libstdc++)
        set_property(TARGET ${_target} PROPERTY LINK_OPTIONS "${_options}")
    endforeach ()
    get_target_property(_libs assimp INTERFACE_LINK_LIBRARIES)
    list(REMOVE_ITEM _libs -static-libgcc -static-libstdc++ -Wl,-Bstatic -lstdc++)
    set_property(TARGET assimp PROPERTY INTERFACE_LINK_LIBRARIES "${_libs}")
    include(FriggaMinGW)
endif ()

FetchContent_Declare(
        imgui
        GIT_REPOSITORY "https://github.com/gilmar-sales/imgui.git"
        GIT_TAG "docking"
        GIT_SHALLOW TRUE
)
# ImGui keeps its context in a global (GImGui): shared, so the Editor, Frigga.dll and the
# gameplay modules use the same context. Every symbol is exported (no IMGUI_API annotations).
set(_frigga_saved_shared "${BUILD_SHARED_LIBS}")
set(_frigga_saved_export_all "${CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS}")
set(BUILD_SHARED_LIBS ON)
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
frigga_fetch_optimized(imgui)
set(BUILD_SHARED_LIBS "${_frigga_saved_shared}")
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS "${_frigga_saved_export_all}")
unset(_frigga_saved_shared)
unset(_frigga_saved_export_all)
if (MINGW)
    target_link_options(imgui PRIVATE -Wl,--exclude-libs,ALL)
endif ()

set(IMGUIZMO_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
# NOTE: ImGuizmo has no version tags upstream; pinned to rolling master on purpose.
# Re-evaluate a commit pin if master ever breaks the Editor build.
FetchContent_Declare(
        imguizmo
        GIT_REPOSITORY "https://github.com/CedricGuillemet/ImGuizmo.git"
        GIT_TAG "master"
        GIT_SHALLOW TRUE
)
frigga_fetch_optimized(imguizmo)
target_link_libraries(imguizmo PUBLIC imgui::imgui)

# Jolt must keep exceptions/RTTI on so it matches Frigga's toolchain.
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
# Jolt compute backends (v5.6+): keep CPU fallback and Vulkan, drop DirectX 12 and Metal.
set(JPH_USE_CPU_COMPUTE ON CACHE BOOL "" FORCE)
# Jolt compiles its Vulkan compute shaders with the dxc that sits next to glslc and never checks
# that it exists, so a toolchain with glslc alone would fail to build.
find_package(Vulkan QUIET)
set(_frigga_jolt_vk OFF)
if (Vulkan_GLSLC_EXECUTABLE)
    string(REPLACE "glslc" "dxc" _frigga_dxc "${Vulkan_GLSLC_EXECUTABLE}")
    if (EXISTS "${_frigga_dxc}")
        set(_frigga_jolt_vk ON)
    endif ()
endif ()
set(JPH_USE_VK ${_frigga_jolt_vk} CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
        JoltPhysics
        GIT_REPOSITORY "https://github.com/jrouwe/JoltPhysics.git"
        GIT_TAG "v5.7.0"
        SOURCE_SUBDIR "Build"
        GIT_SHALLOW TRUE
)
frigga_fetch_optimized(JoltPhysics)

FetchContent_Declare(
        miniaudio
        GIT_REPOSITORY "https://github.com/mackron/miniaudio.git"
        GIT_TAG "0.11.22"
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(miniaudio)

# Recast/Detour: navmesh generation (Recast), path queries and agent crowds (DetourCrowd).
# Static on purpose: Recast keeps no process-global state the Editor or the game modules must
# share, so each binary may own a copy, the same way simdjson is handled. Only the libraries
# the navigation module links are needed; demo, examples and the upstream tests are not built.
set(RECASTNAVIGATION_DEMO OFF CACHE BOOL "" FORCE)
set(RECASTNAVIGATION_EXAMPLES OFF CACHE BOOL "" FORCE)
set(RECASTNAVIGATION_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
        recastnavigation
        GIT_REPOSITORY "https://github.com/recastnavigation/recastnavigation.git"
        GIT_TAG "v1.6.0"
        GIT_SHALLOW TRUE
)
# Scoped: BUILD_SHARED_LIBS and the policy floor are restored right after, so later subprojects
# are unaffected. Recast 1.6.0 still declares cmake_minimum_required(3.1), which CMake 4 rejects
# without this floor; the policy only matters while its own CMakeLists is processed.
set(_frigga_saved_shared "${BUILD_SHARED_LIBS}")
set(_frigga_saved_policy "${CMAKE_POLICY_VERSION_MINIMUM}")
set(BUILD_SHARED_LIBS OFF)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
frigga_fetch_optimized(recastnavigation)
set(BUILD_SHARED_LIBS "${_frigga_saved_shared}")
set(CMAKE_POLICY_VERSION_MINIMUM "${_frigga_saved_policy}")
unset(_frigga_saved_shared)
unset(_frigga_saved_policy)

# zstd: terrain sidecar compression (src/Frigga/Scene/Serialization/TerrainSidecar.cpp). Static
# and private to Frigga: no zstd header reaches a public header, so the Editor, the game host and
# the gameplay modules never see it. Only the library is built; the CLI, tests and the shared
# variant are not needed. Scoped like Recast: every variable touched here is restored after.
FetchContent_Declare(
        zstd
        GIT_REPOSITORY "https://github.com/facebook/zstd.git"
        GIT_TAG "v1.5.7"
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR build/cmake
)
set(_frigga_saved_shared "${BUILD_SHARED_LIBS}")
set(_frigga_saved_zstd_shared "${ZSTD_BUILD_SHARED}")
set(_frigga_saved_zstd_static "${ZSTD_BUILD_STATIC}")
set(_frigga_saved_zstd_programs "${ZSTD_BUILD_PROGRAMS}")
set(_frigga_saved_zstd_tests "${ZSTD_BUILD_TESTS}")
set(BUILD_SHARED_LIBS OFF)
set(ZSTD_BUILD_SHARED OFF)
set(ZSTD_BUILD_STATIC ON)
set(ZSTD_BUILD_PROGRAMS OFF)
set(ZSTD_BUILD_TESTS OFF)
frigga_fetch_optimized(zstd)
set(BUILD_SHARED_LIBS "${_frigga_saved_shared}")
set(ZSTD_BUILD_SHARED "${_frigga_saved_zstd_shared}")
set(ZSTD_BUILD_STATIC "${_frigga_saved_zstd_static}")
set(ZSTD_BUILD_PROGRAMS "${_frigga_saved_zstd_programs}")
set(ZSTD_BUILD_TESTS "${_frigga_saved_zstd_tests}")
unset(_frigga_saved_shared)
unset(_frigga_saved_zstd_shared)
unset(_frigga_saved_zstd_static)
unset(_frigga_saved_zstd_programs)
unset(_frigga_saved_zstd_tests)

# --- FriggaDeps: shared external dependencies + build settings ---------------
add_library(FriggaDeps INTERFACE)
add_library(Frigga::Deps ALIAS FriggaDeps)

target_compile_features(FriggaDeps INTERFACE cxx_std_26)

if (MSVC)
    # /Zi (not /ZI): Edit-and-Continue PDBs serialize linking and bloat rebuilds.
    target_compile_options(FriggaDeps INTERFACE "/Zi")
    target_link_options(FriggaDeps INTERFACE "/INCREMENTAL")
endif ()

target_include_directories(FriggaDeps INTERFACE
        $<INSTALL_INTERFACE:include>
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        ${Vulkan_INCLUDE_DIRS})

target_link_libraries(FriggaDeps INTERFACE
        Freya::Freya
        freyr::freyr
        imgui::imgui
        skirnir::skirnir
        Jolt
        Vulkan::Vulkan
        SDL3::SDL3
        ${CMAKE_DL_LIBS}
)
if (WIN32)
    target_link_libraries(FriggaDeps INTERFACE dbghelp)
endif ()
target_compile_definitions(FriggaDeps INTERFACE FRIGGA_VERSION_STRING="${FRIGGA_VERSION}")
