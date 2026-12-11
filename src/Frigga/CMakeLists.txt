# Frigga engine library.
#
# Every engine module is an OBJECT library (see cmake/FriggaModules.cmake); all
# of them are archived into the single libfrigga.a the SDK contract expects.
# The first module owns the std-only, PRIVATE PCH: consumers (Editor/tests)
# must not inherit it, and non-GUI engine code must not pay for ImGui.
include(FriggaModules)

frigga_add_module(FriggaBase DIRS Serialization Diagnostics Graphics Rendering)
frigga_add_module(FriggaAsset DIRS Asset Animation)
frigga_add_module(FriggaScene DIRS Scene)
frigga_add_module(FriggaECS DIRS ECS)
frigga_add_module(FriggaPhysics DIRS Physics)
frigga_add_module(FriggaAudio DIRS Audio)
frigga_add_module(FriggaInput DIRS Input)
frigga_add_module(FriggaModule DIRS Module)
frigga_add_module(FriggaGui DIRS Gui Editor)
frigga_add_module(FriggaCore DIRS Core Render FILES Frigga.cpp)

# libfrigga.a: every module's objects in one archive (SDK contract).
set(_frigga_objects)
foreach (_module IN LISTS FRIGGA_MODULE_TARGETS)
    list(APPEND _frigga_objects $<TARGET_OBJECTS:${_module}>)
endforeach ()
add_library(Frigga STATIC ${_frigga_objects})
add_library(Frigga::Frigga ALIAS Frigga)
# Legacy name, kept for in-tree consumers and existing docs.
add_library(frigga::frigga ALIAS Frigga)
set_target_properties(Frigga PROPERTIES
        OUTPUT_NAME frigga
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# Same contract as FriggaSdk.cmake: public headers rely on Macro.hpp being
# force-included (FRIGGA_NAMESPACE, BIT), so in-tree consumers get it too.
set(_frigga_macro_header "${PROJECT_SOURCE_DIR}/include/Frigga/Macro.hpp")
target_compile_options(Frigga INTERFACE
        "$<$<CXX_COMPILER_ID:MSVC>:/FI${_frigga_macro_header}>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:SHELL:-include ${_frigga_macro_header}>")
target_link_libraries(Frigga PUBLIC Frigga::Deps)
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
        Audio/MiniaudioEngine.cpp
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
