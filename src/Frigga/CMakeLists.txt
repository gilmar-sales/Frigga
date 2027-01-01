# Frigga engine library.
#
# Every engine module is an OBJECT library (see cmake/FriggaModules.cmake); all
# of them are linked into the single Frigga.dll (libFrigga.so) the SDK ships.
# The first module owns the std-only, PRIVATE PCH: consumers (Editor/tests)
# must not inherit it, and non-GUI engine code must not pay for ImGui.
include(FriggaModules)

frigga_add_module(FriggaBase DIRS Serialization Diagnostics Graphics Rendering)
frigga_add_module(FriggaAsset DIRS Asset Animation)
target_link_libraries(FriggaAsset PRIVATE assimp)
frigga_add_module(FriggaScene DIRS Scene)
# zstd (static) compresses the terrain sidecar; headers stay in the .cpp only.
target_link_libraries(FriggaScene PRIVATE libzstd_static)
frigga_add_module(FriggaECS DIRS ECS)
frigga_add_module(FriggaPhysics DIRS Physics)
frigga_add_module(FriggaNavigation DIRS Navigation)
# Include directories only; the static archives are linked by Frigga below.
target_link_libraries(FriggaNavigation PRIVATE Recast Detour DetourCrowd)
frigga_add_module(FriggaAudio DIRS Audio)
frigga_add_module(FriggaInput DIRS Input)
frigga_add_module(FriggaModule DIRS Module)
frigga_add_module(FriggaGui DIRS Gui Editor)
frigga_add_module(FriggaCore DIRS Core Render Terrain FILES Frigga.cpp)
# The stb_image header Freya vendors, to average grass textures.
target_include_directories(FriggaCore PRIVATE "${freya_SOURCE_DIR}/src")

# Frigga.dll (libFrigga.so off Windows). Like Freyr, Freya, Skirnir, simdjson, ImGui and SDL3 it
# is shared by the Editor, the game host and every gameplay module, so engine singletons exist
# exactly once per process.
set(_frigga_objects)
foreach (_module IN LISTS FRIGGA_MODULE_TARGETS)
    list(APPEND _frigga_objects $<TARGET_OBJECTS:${_module}>)
endforeach ()
add_library(Frigga SHARED ${_frigga_objects})
add_library(Frigga::Frigga ALIAS Frigga)
# Legacy name, kept for in-tree consumers and existing docs.
add_library(frigga::frigga ALIAS Frigga)
set_target_properties(Frigga PROPERTIES
        OUTPUT_NAME Frigga
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        POSITION_INDEPENDENT_CODE ON)
# Only what carries FRI_API (include/Frigga/Export.hpp) is exported; see FriggaModules.cmake for
# the hidden-by-default visibility the objects are compiled with.
if (WIN32)
    set_target_properties(Frigga PROPERTIES PREFIX "")
endif ()

# Jolt, miniaudio and perfetto-style internals are linked privately; the shared dependencies are
# part of the public interface so consumers import them from their own DLLs.
# Recast/Detour and zstd are static and linked privately: their headers never reach the public API,
# and OBJECT libraries do not propagate link dependencies, so they are attached to Frigga itself.
target_link_libraries(Frigga
        PRIVATE
        Frigga::Deps
        assimp
        Recast
        Detour
        DetourCrowd
        libzstd_static
        PUBLIC
        "$<COMPILE_ONLY:Frigga::Deps>"
        Freya::Freya
        freyr::freyr
        imgui::imgui
        skirnir::skirnir
        SDL3::SDL3
        Vulkan::Vulkan)
if (WIN32)
    target_link_libraries(Frigga PUBLIC dbghelp)
endif ()

# Same contract as FriggaSdk.cmake: public headers rely on Macro.hpp being
# force-included (FRIGGA_NAMESPACE, BIT), so in-tree consumers get it too.
set(_frigga_macro_header "${PROJECT_SOURCE_DIR}/include/Frigga/Macro.hpp")
target_compile_options(Frigga INTERFACE
        "$<$<CXX_COMPILER_ID:MSVC>:/FI${_frigga_macro_header}>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:SHELL:-include ${_frigga_macro_header}>")
if (UNIX AND NOT APPLE)
    target_link_libraries(Frigga PRIVATE pthread m)
endif ()

# --- Per-file settings (source properties are directory-scoped: keep them here)
# Static-reflection JSON codecs instantiate large templates. Keep optimized builds
# practical without changing the optimization level of the scene/ECS logic.
set_source_files_properties(
        Scene/SceneSerializationClipboardJson.cpp
        Scene/SceneSerializationPrefabJson.cpp
        Scene/SceneSerializationSceneJson.cpp
        PROPERTIES COMPILE_OPTIONS "$<$<AND:$<CXX_COMPILER_ID:GNU,Clang>,$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>>:-O1>"
)
target_include_directories(FriggaAudio PRIVATE ${miniaudio_SOURCE_DIR})
set_source_files_properties(
        Audio/Engine/MiniaudioImpl.cpp
        PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
)
set_source_files_properties(
        Physics/JoltPhysicsWorld.cpp
        PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
        COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:GNU,Clang>:-fno-reflection>"
)

# Headers are seeded at configure time; refresh them on every frigga build so
# new public APIs reach published game hosts without
# requiring a full CMake reconfigure.
add_custom_command(TARGET Frigga POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${PROJECT_SOURCE_DIR}/include/Frigga"
        "${FRIGGA_SDK_DIR}/include/Frigga"
        COMMENT "Sync Frigga public headers into Sdk")

# Per-frame sources that dominate a Debug frame at -O0 (draw submission, physics write-back and
# transform propagation, instantiated in Frigga.cpp's TUs) are optimized there too. Turn the option
# off to step through them.
if (FRIGGA_OPTIMIZE_RENDER_IN_DEBUG AND CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT MSVC)
    set_source_files_properties(
            Render/SceneRenderer.cpp
            Render/TerrainDrawCache.cpp
            ECS/Systems/PhysicsSystem.cpp
            ECS/TransformPolicy.cpp
            ECS/TransformUtil.cpp
            Frigga.cpp
            # The DSP runs on the audio thread: 64 filtered voices cost a third of a core at -O0.
            Audio/Dsp/DistortionEffect.cpp
            Audio/Dsp/DynamicsEffects.cpp
            Audio/Dsp/EffectBase.cpp
            Audio/Dsp/FilterEffects.cpp
            Audio/Dsp/TimeEffects.cpp
            Audio/Dsp/VoiceFilter.cpp
            PROPERTIES COMPILE_OPTIONS "-O2")
endif ()
