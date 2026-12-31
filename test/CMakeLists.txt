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
        assimp
        Frigga::Frigga
        Frigga::EditorServices
        GTest::gtest_main
)

if(MINGW)
    frigga_copy_mingw_runtime(FriggaTests)
endif()

# Freya and Skirnir are shared libraries: the test binary loads them from its own directory.
foreach (_shared_dep IN ITEMS Freya::Freya freyr::freyr imgui::imgui skirnir::skirnir SDL3::SDL3)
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
    # Gameplay modules import the engine API from the shared library.
    target_link_libraries(FriggaTests PRIVATE ${CMAKE_DL_LIBS})

    add_library(prefab_module_probe SHARED Support/PrefabModuleProbe.cpp)
    target_compile_features(prefab_module_probe PRIVATE cxx_std_26)
    target_link_libraries(prefab_module_probe PRIVATE Frigga::Frigga)
    target_link_options(prefab_module_probe PRIVATE -Wl,--no-undefined)
    set_target_properties(prefab_module_probe PROPERTIES
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    add_dependencies(FriggaTests prefab_module_probe)
    target_compile_definitions(FriggaTests PRIVATE
            FRIGGA_ENGINE_LIBRARY="$<TARGET_FILE:Frigga>"
            FRIGGA_PREFAB_MODULE_PROBE="$<TARGET_FILE:prefab_module_probe>")
endif()

foreach(version IN ITEMS 1 2)
    set(probe reload_module_v${version})
    add_library(${probe} MODULE Support/ReloadModuleProbe.cpp)
    target_compile_features(${probe} PRIVATE cxx_std_26)
    target_compile_definitions(${probe} PRIVATE FRI_MODULE_EXPORTS RELOAD_VERSION=${version})
    target_link_libraries(${probe} PRIVATE Frigga::Frigga)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND UNIX)
        # Let dlclose actually unmap the probe, even with template statics.
        target_compile_options(${probe} PRIVATE -fno-gnu-unique)
    endif()
    add_dependencies(FriggaTests ${probe})
    set_property(SOURCE Engine/Module/GameplayModuleHostSpec.cpp APPEND PROPERTY
            COMPILE_DEFINITIONS RELOAD_MODULE_V${version}="$<TARGET_FILE:${probe}>")
endforeach()

add_library(stale_sdk_module_probe MODULE Support/ReloadModuleProbe.cpp)
target_compile_definitions(stale_sdk_module_probe PRIVATE
        FRI_MODULE_EXPORTS RELOAD_VERSION=1 FRIGGA_MODULE_SDK_ABI_VERSION=0u)
add_library(no_sdk_abi_module_probe MODULE Support/NoSdkAbiModuleProbe.cpp)
target_compile_definitions(no_sdk_abi_module_probe PRIVATE FRI_MODULE_EXPORTS)
foreach(probe IN ITEMS stale_sdk_module_probe no_sdk_abi_module_probe)
    target_compile_features(${probe} PRIVATE cxx_std_26)
    target_link_libraries(${probe} PRIVATE Frigga::Frigga)
    add_dependencies(FriggaTests ${probe})
endforeach()
set_property(SOURCE Engine/Module/GameplayModuleHostSpec.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS
        STALE_SDK_MODULE="$<TARGET_FILE:stale_sdk_module_probe>"
        NO_SDK_ABI_MODULE="$<TARGET_FILE:no_sdk_abi_module_probe>")

add_library(play_events_module_probe MODULE Support/PlayEventsModuleProbe.cpp)
target_compile_features(play_events_module_probe PRIVATE cxx_std_26)
target_compile_definitions(play_events_module_probe PRIVATE FRI_MODULE_EXPORTS)
target_link_libraries(play_events_module_probe PRIVATE Frigga::Frigga)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND UNIX)
    target_compile_options(play_events_module_probe PRIVATE -fno-gnu-unique)
endif()
add_dependencies(FriggaTests play_events_module_probe)
set_property(SOURCE Engine/Scene/SimulationEventsSpec.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS PLAY_EVENTS_MODULE="$<TARGET_FILE:play_events_module_probe>")

gtest_discover_tests(FriggaTests
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        DISCOVERY_TIMEOUT 60
)

set_source_files_properties(Editor/ShaderGraphCompilerSpec.cpp PROPERTIES
        COMPILE_DEFINITIONS "FRIGGA_TEST_SHADER_SOURCES=\"${CMAKE_BINARY_DIR}/Resources/ShaderGraph\"")
