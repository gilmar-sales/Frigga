# Engine module targets.
#
# Each engine module is an OBJECT library (FriggaBase, FriggaECS, ...), so it
# owns its source list and per-module compile settings, while `Frigga` still
# links every object into the single Frigga.dll (and `FriggaEngine` archives them into
# libfrigga.a for the export-table generator, see src/Frigga/CMakeLists.txt).
#
# Modules are NOT linked to each other: the engine headers form one include
# cycle (ECS <-> Scene <-> Asset <-> Animation <-> Audio), so a static-library
# dependency graph between them would not be acyclic. All modules share the
# FriggaDeps interface target instead.

# frigga_add_module(<Name> [DIRS <dir>...] [FILES <file>...])
#   DIRS  directories under src/Frigga, globbed recursively (and the matching
#         include/Frigga/<dir> headers, for IDE visibility)
#   FILES sources relative to src/Frigga
# Every module is appended to the FRIGGA_MODULE_TARGETS list in the caller scope.
function(frigga_add_module NAME)
    cmake_parse_arguments(MOD "" "" "DIRS;FILES" ${ARGN})

    set(_sources)
    foreach (_dir IN LISTS MOD_DIRS)
        file(GLOB_RECURSE _found CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/Frigga/${_dir}/*.cpp"
                "${PROJECT_SOURCE_DIR}/include/Frigga/${_dir}/*.hpp"
                "${PROJECT_SOURCE_DIR}/include/Frigga/${_dir}/*.h")
        list(APPEND _sources ${_found})
    endforeach ()
    foreach (_file IN LISTS MOD_FILES)
        list(APPEND _sources "${PROJECT_SOURCE_DIR}/src/Frigga/${_file}")
    endforeach ()

    add_library(${NAME} OBJECT ${_sources})

    string(REGEX REPLACE "^Frigga" "" _short "${NAME}")
    add_library(Frigga::${_short} ALIAS ${NAME})

    target_link_libraries(${NAME} PRIVATE Frigga::Deps)
    # These objects end up in Frigga.dll: FRI_API (Export.hpp) must expand to dllexport, and
    # non-Windows shared objects need PIC.
    target_compile_definitions(${NAME} PRIVATE FRI_BUILDING_DLL)
    set_target_properties(${NAME} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(${NAME} PRIVATE
            ${PROJECT_SOURCE_DIR}/src
            ${PROJECT_SOURCE_DIR}/include/Frigga)

    # One std-only PCH, built by the first module and shared by the rest.
    if (NOT FRIGGA_PCH_OWNER)
        target_precompile_headers(${NAME} PRIVATE "${PROJECT_SOURCE_DIR}/src/Frigga/pch.hpp")
        set(FRIGGA_PCH_OWNER ${NAME} PARENT_SCOPE)
    else ()
        target_precompile_headers(${NAME} REUSE_FROM ${FRIGGA_PCH_OWNER})
    endif ()

    list(APPEND FRIGGA_MODULE_TARGETS ${NAME})
    set(FRIGGA_MODULE_TARGETS ${FRIGGA_MODULE_TARGETS} PARENT_SCOPE)
endfunction()
