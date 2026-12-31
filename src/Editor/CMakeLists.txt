# Frigga Editor.
#
#   FriggaEditorServices  headless editor services (project files, scaffolding,
#                         migration, publish pipeline, paths, preferences,
#                         asset catalog and thumbnails, MCP diagnostics).
#                         No ImGui; unit tests link it directly.
#                         Must not include anything from the UI directories.
#   Editor                ImGui application: App/ (entry point, layers, session),
#                         Panels/, Ui/, Workflows/, Viewport/, Theme/, Selection/, Mcp/.

# NOTE: globs use CONFIGURE_DEPENDS so `cmake --build` picks up new files
# (Ninja re-globs automatically on the next build).
set(_editor_service_dirs Project Publish Paths Preferences Diagnostics Assets History AnimGraph Audio Shading)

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
# Asset thumbnails: assimp for models, the stb_image header Freya vendors for images.
target_link_libraries(FriggaEditorServices PRIVATE assimp)
target_include_directories(FriggaEditorServices PRIVATE "${freya_SOURCE_DIR}/src")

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
        imguizmo::imguizmo
        Frigga::EditorServices
)

target_include_directories(Editor PRIVATE
        "${PROJECT_SOURCE_DIR}/src"
        "${freya_SOURCE_DIR}/src"
)

add_dependencies(Editor FriggaSdkLibraries FriggaSdkSync)

if (WIN32)
    # EditorMcpService talks to the MCP bridge over Winsock.
    target_link_libraries(Editor PRIVATE ws2_32)
endif ()

# --- Shared runtime -------------------------------------------------------------
# Frigga, Freya, Skirnir and SDL3 are shared libraries: Editor.exe and the gameplay modules load
# them from the Editor's directory (Frigga.dll is built straight into it). Modules import
# Frigga.dll directly, so the Editor exports nothing to them.
foreach (_shared_dep IN ITEMS Freya::Freya freyr::freyr imgui::imgui skirnir::skirnir SDL3::SDL3)
    get_target_property(_dep_type ${_shared_dep} TYPE)
    if (_dep_type STREQUAL "SHARED_LIBRARY")
        add_custom_command(TARGET Editor POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:${_shared_dep}>"
                "$<TARGET_FILE_DIR:Editor>"
                COMMENT "Copy ${_shared_dep} shared library next to Editor")
    endif ()
endforeach ()

# --- Engine pack -----------------------------------------------------------------
# UI fonts, shaders, bundled modules plus ProjectTemplate for new games.
# NOTE: configure-time file(COPY) is intentional — Editor resolves
# "./Resources" relative to the build dir at launch. After adding resource
# files, re-run `cmake -S . -B build` so they are re-copied.
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/Resources" DESTINATION ${CMAKE_BINARY_DIR})
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/Resources/Fonts")
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/Resources/OpenSans.ttf"
        DESTINATION "${CMAKE_BINARY_DIR}/Resources/Fonts")
file(REMOVE "${CMAKE_BINARY_DIR}/Resources/OpenSans.ttf")

if (MINGW)
    frigga_copy_mingw_runtime(Editor)
endif ()

# Keep the graph compiler's fragment contract in sync with the pinned Freya.
set(_graph_sources "${CMAKE_BINARY_DIR}/Resources/ShaderGraph")
foreach (_shader IN ITEMS DeferredCompressed/gbuffer.frag Include/material_gpu.inc
        Include/pbr_sample.inc Include/pbr_common.inc Include/gbuffer.inc Include/velocity.inc
        Include/material_globals.inc Include/specular_aa.inc)
    configure_file("${freya_SOURCE_DIR}/Shaders/${_shader}" "${_graph_sources}/${_shader}" COPYONLY)
endforeach ()
