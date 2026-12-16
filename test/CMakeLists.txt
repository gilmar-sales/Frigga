# Frigga unit tests (GoogleTest). Enabled by FRIGGA_BUILD_TESTS (cmake/FriggaOptions.cmake).

set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
        googletest
        GIT_REPOSITORY "https://github.com/google/googletest.git"
        GIT_TAG "v1.17.0"
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(googletest)

include(GoogleTest)

file(GLOB_RECURSE FRIGGA_TEST_SRC CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/*Spec.cpp
)

add_executable(FriggaTests
        ${FRIGGA_TEST_SRC}
        Support/EmptyApp.hpp
        # Runtime sources are an SDK template (no in-tree target); compile the
        # pieces under test directly.
        ${PROJECT_SOURCE_DIR}/src/Runtime/RuntimeProject.cpp
)

target_compile_features(FriggaTests PRIVATE cxx_std_26)
target_precompile_headers(FriggaTests PRIVATE "${PROJECT_SOURCE_DIR}/src/Frigga/pch.hpp")
target_compile_definitions(FriggaTests PRIVATE
        FRIGGA_TEST_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
        FRIGGA_SOURCE_ROOT="${PROJECT_SOURCE_DIR}"
)

target_include_directories(FriggaTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Support
        ${PROJECT_SOURCE_DIR}/src/Runtime
)

target_link_libraries(FriggaTests PRIVATE
        Frigga::Frigga
        Frigga::EditorServices
        GTest::gtest_main
)

if(MINGW)
    # Same runtime linkage as the Editor and gameplay modules: a libstdc++-6.dll from another
    # toolchain on PATH (e.g. /ucrt64/bin under Git Bash) lacks symbols and fails with 127.
    target_link_options(FriggaTests PRIVATE -static-libgcc -static-libstdc++)
endif()

# Freya and Skirnir are shared libraries: the test binary loads them from its own directory.
foreach (_shared_dep IN ITEMS Freya::Freya freyr::freyr imgui::imgui simdjson::simdjson skirnir::skirnir SDL3::SDL3)
    get_target_property(_dep_type ${_shared_dep} TYPE)
    if (_dep_type STREQUAL "SHARED_LIBRARY")
        add_custom_command(TARGET FriggaTests POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:${_shared_dep}>"
                "$<TARGET_FILE_DIR:FriggaTests>"
                COMMENT "Copy ${_shared_dep} shared library next to FriggaTests")
    endif ()
endforeach ()

if(UNIX AND NOT APPLE)
    # Gameplay modules leave Frigga symbols UND; host must export them for dlopen.
    target_link_options(FriggaTests PRIVATE -Wl,--export-dynamic)

    add_library(prefab_module_probe SHARED Support/PrefabModuleProbe.cpp)
    target_compile_features(prefab_module_probe PRIVATE cxx_std_26)
    target_compile_options(prefab_module_probe PRIVATE -std=gnu++26)
    target_link_options(prefab_module_probe PRIVATE -Wl,--allow-shlib-undefined)
    set_target_properties(prefab_module_probe PROPERTIES
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    add_dependencies(FriggaTests prefab_module_probe)
    target_compile_definitions(FriggaTests PRIVATE
            FRIGGA_PREFAB_MODULE_PROBE="$<TARGET_FILE:prefab_module_probe>")
endif()

gtest_discover_tests(FriggaTests
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        DISCOVERY_TIMEOUT 60
)
