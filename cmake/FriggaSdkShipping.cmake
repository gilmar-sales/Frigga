# The shipping SDK flavor: the engine built in Release without Freyr profiling, packed into
# Sdk/lib/shipping for published games. It is a second build of the engine and its dependencies,
# so it is not part of ALL:
#
#   cmake --build <build> --target FriggaSdkShipping
if (NOT PROJECT_IS_TOP_LEVEL)
    return()
endif ()

set(_shipping_args
        "-DFRIGGA_SOURCE=${PROJECT_SOURCE_DIR}"
        "-DFRIGGA_BINARY=${CMAKE_BINARY_DIR}"
        "-DFRIGGA_SDK_DIR=${FRIGGA_SDK_DIR}"
        "-DFRIGGA_GENERATOR=${CMAKE_GENERATOR}"
        "-DFRIGGA_C_COMPILER=${CMAKE_C_COMPILER}"
        "-DFRIGGA_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DFRIGGA_VERSION=${FRIGGA_VERSION}")
add_custom_target(FriggaSdkShipping
        COMMAND ${CMAKE_COMMAND} ${_shipping_args}
        -P "${PROJECT_SOURCE_DIR}/cmake/BuildSdkShipping.cmake"
        USES_TERMINAL
        VERBATIM)
# The SDK headers and their stamp must describe the same sources as the shipping binaries.
add_dependencies(FriggaSdkShipping FriggaSdkLibraries FriggaSdkSync)
