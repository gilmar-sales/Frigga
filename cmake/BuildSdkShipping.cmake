# Script behind the FriggaSdkShipping target (cmake/FriggaSdkShipping.cmake).
set(_build "${FRIGGA_BINARY}/shipping")

set(_configure
        -S "${FRIGGA_SOURCE}" -B "${_build}" -G "${FRIGGA_GENERATOR}"
        -DCMAKE_BUILD_TYPE=Release
        "-DCMAKE_C_COMPILER=${FRIGGA_C_COMPILER}"
        "-DCMAKE_CXX_COMPILER=${FRIGGA_CXX_COMPILER}"
        "-DFRIGGA_VERSION=${FRIGGA_VERSION}"
        -DFRIGGA_PROFILING=OFF
        -DFRIGGA_BUILD_TESTS=OFF
        -DFRIGGA_BUILD_BENCHMARKS=OFF)
# Reuse the dependency sources this build already downloaded.
file(GLOB _sources "${FRIGGA_BINARY}/_deps/*-src")
foreach (_source IN LISTS _sources)
    get_filename_component(_name "${_source}" NAME)
    string(REGEX REPLACE "-src$" "" _name "${_name}")
    string(TOUPPER "${_name}" _name)
    list(APPEND _configure "-DFETCHCONTENT_SOURCE_DIR_${_name}=${_source}")
endforeach ()

execute_process(COMMAND ${CMAKE_COMMAND} ${_configure} COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${CMAKE_COMMAND} --build "${_build}" --target FriggaSdkLibraries
        COMMAND_ERROR_IS_FATAL ANY)

set(_destination "${FRIGGA_SDK_DIR}/lib/shipping")
file(REMOVE_RECURSE "${_destination}")
file(COPY "${_build}/Sdk/lib/" DESTINATION "${_destination}")
# Written last: an interrupted build leaves no stamp, and the flavor is rejected.
execute_process(COMMAND ${CMAKE_COMMAND}
        "-DFRIGGA_SOURCE=${FRIGGA_SOURCE}"
        "-DFRIGGA_STAMP=${_destination}/engine.stamp"
        -P "${FRIGGA_SOURCE}/cmake/FriggaEngineStamp.cmake"
        COMMAND_ERROR_IS_FATAL ANY)
