# Frigga Editor.
#
#   FriggaEditorServices  headless editor services (project files, scaffolding,
#                         migration, publish pipeline, paths, preferences).
#                         No ImGui; unit tests link it directly.
#                         Must not include anything from the UI directories.
#   Editor                ImGui application: App/ (entry point, layers, session),
#                         Panels/, Ui/, Workflows/, Viewport/, Theme/, Selection/, Mcp/.

# NOTE: globs use CONFIGURE_DEPENDS so `cmake --build` picks up new files
# (Ninja re-globs automatically on the next build).
set(_editor_service_dirs Project Publish Paths Preferences)

set(_editor_service_src)
foreach (_dir IN LISTS _editor_service_dirs)
    file(GLOB_RECURSE _found CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/${_dir}/*.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/${_dir}/*.hpp")
    list(APPEND _editor_service_src ${_found})
endforeach ()

add_library(FriggaEditorServices STATIC ${_editor_service_src})
add_library(Frigga::EditorServices ALIAS FriggaEditorServices)
target_compile_features(FriggaEditorServices PUBLIC cxx_std_26)
target_precompile_headers(FriggaEditorServices PRIVATE "${PROJECT_SOURCE_DIR}/src/Frigga/pch.hpp")
target_include_directories(FriggaEditorServices PUBLIC
        "${PROJECT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(FriggaEditorServices PUBLIC Frigga::Frigga)

# --- Editor executable ----------------------------------------------------------
file(GLOB_RECURSE _editor_src CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/*.hpp")
list(FILTER _editor_src EXCLUDE REGEX "/Resources/")
list(REMOVE_ITEM _editor_src ${_editor_service_src})

add_executable(Editor ${_editor_src})
set_target_properties(Editor PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
if (WIN32)
    set_target_properties(Editor PROPERTIES WIN32_EXECUTABLE "$<CONFIG:Release>")
    # Executable icon (Explorer / taskbar). Generated rc uses an absolute path,
    # same approach as cmake/FriggaSdk.cmake's version resource.
    set(_editor_icon_rc "${CMAKE_CURRENT_BINARY_DIR}/EditorIcon.rc")
    file(WRITE "${_editor_icon_rc}"
            "1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/Resources/Branding/Frigga.ico\"\n")
    target_sources(Editor PRIVATE "${_editor_icon_rc}")
endif ()

target_compile_features(Editor PUBLIC cxx_std_26)
target_precompile_headers(Editor PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/pch.hpp")

target_link_libraries(Editor PUBLIC
        Frigga::Frigga
        Frigga::EditorServices
        imguizmo::imguizmo
)

target_include_directories(Editor PRIVATE
        "${PROJECT_SOURCE_DIR}/src"
        "${freya_SOURCE_DIR}/src"
)

add_dependencies(Editor FriggaSdkLibraries)

# --- Gameplay module exports ------------------------------------------------------
# Expose Freyr/Frigga/Skirnir/simdjson (+ filtered Freya screen UI) to modules.
# Linux: undefined refs in the .so bind to the host at dlopen (--export-dynamic).
# Prefab/inspector/UI .o files are keep-alived from GameplayModuleHost so static
# GC does not drop APIs modules call (fg::Prefab::Load, fra::UiContext, …).
# Windows: PE allows ≤65535 exports, so we cannot --export-all-symbols on the
# full Editor. cmake/GenerateModuleExports.cmake dumps the runtime archives
# (no namespace allowlist for frigga/freyr/skirnir/simdjson; Freya filtered) into
# a .def that feeds ENABLE_EXPORTS' implib.
set_target_properties(Editor PROPERTIES ENABLE_EXPORTS TRUE)
if (UNIX AND NOT APPLE)
    target_link_options(Editor PRIVATE -Wl,--export-dynamic)
elseif (APPLE)
    target_link_options(Editor PRIVATE -Wl,-export_dynamic)
endif ()
if (WIN32 AND CMAKE_NM)
    set(_module_exports "${CMAKE_BINARY_DIR}/frigga_module_exports.def")
    # Screen UI + façade APIs modules call on the host Renderer / TexturePool.
    set(_freya_module_filter
            "_ZN3fra9UiContext|_ZNK3fra9UiContext|_ZN3fra8Renderer12GetUiContext|_ZN3fra8Renderer9GetUiDraw|_ZN3fra8Renderer16GetBillboardDraw|3fra10SplineRope|_ZN3fra16RendererAdvanced16GetViewportImage|_ZNK3fra6Window8GetWidth|_ZNK3fra6Window9GetHeight|_ZN3fra8Renderer(15AddModelPreview|18RemoveModelPreview)|_ZN3fra(20MakeDirectionalLight|14MakePointLight|13MakeSpotLight|13MakeAreaLight)|_Z(TV|TI|TS)?NK?3fra(11TexturePool|6UiDraw|14UiModelPreview|5Scene|12LightService)|3fra13BillboardDraw")
    # Public API only: drop Impl internals and private helpers of the same classes.
    set(_freya_module_exclude
            "4Impl|pushUnlocked|pushConnectedUnlocked|pushImageUnlocked|applyLightUpdate|enqueueOrApplyUpdate|mutateLight|markContentDirty|markTopologyDirty")
    add_custom_command(
            OUTPUT "${_module_exports}"
            COMMAND ${CMAKE_COMMAND}
            -D "NM=${CMAKE_NM}"
            -D "LIB0=$<TARGET_FILE:Frigga>"
            -D "LIB1=$<TARGET_FILE:freyr>"
            -D "LIB2=$<TARGET_FILE:skirnir>"
            -D "LIB3=$<TARGET_FILE:simdjson>"
            -D "LIB4=$<TARGET_FILE:Freya>"
            -D "FILTER4=${_freya_module_filter}"
            -D "EXCLUDE4=${_freya_module_exclude}"
            -D "OUT=${_module_exports}"
            -P "${PROJECT_SOURCE_DIR}/cmake/GenerateModuleExports.cmake"
            DEPENDS Frigga freyr skirnir simdjson Freya
            "${PROJECT_SOURCE_DIR}/cmake/GenerateModuleExports.cmake"
            VERBATIM
            COMMENT "Generate gameplay module export table")
    target_sources(Editor PRIVATE "${_module_exports}")
    add_custom_command(TARGET Editor POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_LINKER_FILE:Editor>"
            "${FRIGGA_SDK_DIR}/$<TARGET_LINKER_FILE_NAME:Editor>"
            COMMENT "Pack Editor import lib into Sdk for gameplay modules")
endif ()

# --- Engine pack -----------------------------------------------------------------
# UI fonts, shaders, bundled modules plus ProjectTemplate for new games.
# NOTE: configure-time file(COPY) is intentional — Editor resolves
# "./Resources" relative to the build dir at launch. After adding resource
# files, re-run `cmake -S . -B build` so they are re-copied.
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/Resources" DESTINATION ${CMAKE_BINARY_DIR})
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/Resources/Fonts")
file(COPY
        "${CMAKE_CURRENT_SOURCE_DIR}/Resources/OpenSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/Resources/BootstrapIconsFont.ttf"
        DESTINATION "${CMAKE_BINARY_DIR}/Resources/Fonts")
file(REMOVE
        "${CMAKE_BINARY_DIR}/Resources/OpenSans.ttf"
        "${CMAKE_BINARY_DIR}/Resources/BootstrapIconsFont.ttf")
