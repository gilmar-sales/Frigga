# Copy the engine + dependency archives into ${FRIGGA_SDK_DIR}/lib so gameplay
# modules can link against them (headers are packed by PackFriggaSdk.cmake).
# Include after the Frigga target exists.

set(_FRIGGA_SDK_BINARY_STAMP "${FRIGGA_SDK_DIR}/.engine-libraries.stamp")
set(_FRIGGA_SDK_BINARY_TARGETS
        Frigga
        Freya::Freya
        freyr::freyr
        imgui::imgui
        simdjson
        skirnir::skirnir
        Jolt
        SDL3::SDL3)
# Freya transitive deps (and optional profiling) — pack when available.
# zlibstatic comes from Assimp's contrib zlib (ASSIMP_BUILD_ZLIB).
# shaderc_combined bundles shaderc + glslang + SPIRV-Tools (Freya's runtime ShaderCompiler).
foreach (_optional IN ITEMS assimp meshoptimizer perfetto zlibstatic shaderc_combined)
    if (TARGET ${_optional})
        list(APPEND _FRIGGA_SDK_BINARY_TARGETS ${_optional})
    endif ()
endforeach ()
# copy_if_different keeps the SDK stamp cheap: unchanged archives are not
# re-copied, so FriggaSdkLibraries stays a no-op ALL target on Debug rebuilds.
set(_FRIGGA_SDK_COPY_COMMANDS
        COMMAND ${CMAKE_COMMAND} -E make_directory "${FRIGGA_SDK_DIR}/lib")
foreach (_target IN LISTS _FRIGGA_SDK_BINARY_TARGETS)
    list(APPEND _FRIGGA_SDK_COPY_COMMANDS
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:${_target}>"
            "${FRIGGA_SDK_DIR}/lib/$<TARGET_FILE_NAME:${_target}>")
endforeach ()
# Frigga, Freya and Skirnir are shared libraries: modules link their import libs
# (libFrigga.dll.a, libFreya.dll.a, libskirnir.dll.a) and load Freya.dll / skirnir.dll at runtime.
foreach (_shared IN ITEMS Frigga Freya::Freya freyr::freyr imgui::imgui skirnir::skirnir SDL3::SDL3)
    list(APPEND _FRIGGA_SDK_COPY_COMMANDS
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_LINKER_FILE:${_shared}>"
            "${FRIGGA_SDK_DIR}/lib/$<TARGET_LINKER_FILE_NAME:${_shared}>")
endforeach ()
add_custom_command(
        OUTPUT "${_FRIGGA_SDK_BINARY_STAMP}"
        ${_FRIGGA_SDK_COPY_COMMANDS}
        COMMAND ${CMAKE_COMMAND} -E touch "${_FRIGGA_SDK_BINARY_STAMP}"
        DEPENDS ${_FRIGGA_SDK_BINARY_TARGETS})
add_custom_target(FriggaSdkLibraries ALL DEPENDS "${_FRIGGA_SDK_BINARY_STAMP}")

# build/Sdk is first populated at configure time (PackFriggaSdk.cmake), but the compiled shaders
# (and edits to FriggaSdk.cmake / Runtime) only change at build time. Without this sync, "Publish
# Game" would ship whatever shaders existed when CMake last configured. The stamp-less
# copy_directory_if_different keeps it a cheap no-op when nothing changed.
set(_FRIGGA_SDK_SYNC_DEPS Frigga)
if (TARGET Shaders)
    list(APPEND _FRIGGA_SDK_SYNC_DEPS Shaders)
endif ()
add_custom_target(FriggaSdkSync ALL
        COMMAND ${CMAKE_COMMAND} "-DFRIGGA_SOURCE=${CMAKE_SOURCE_DIR}"
        "-DFRIGGA_STAMP=${FRIGGA_SDK_DIR}/engine.stamp"
        -P "${CMAKE_SOURCE_DIR}/cmake/FriggaEngineStamp.cmake"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/cmake/FriggaSdk.cmake" "${FRIGGA_SDK_DIR}/cmake/FriggaSdk.cmake"
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_SOURCE_DIR}/src/Runtime" "${FRIGGA_SDK_DIR}/Runtime"
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_BINARY_DIR}/Resources/Shaders" "${FRIGGA_SDK_DIR}/Resources/Shaders"
        COMMENT "Sync shaders, Runtime and FriggaSdk.cmake into the SDK"
        VERBATIM)
add_dependencies(FriggaSdkSync ${_FRIGGA_SDK_SYNC_DEPS})
