# Fingerprint of everything that shapes the engine binaries. A flavor built from other sources
# than the SDK headers must never be linked, so FriggaSdk.cmake compares two of these.
#
#   cmake -DFRIGGA_SOURCE=<repo> -DFRIGGA_STAMP=<file> -P FriggaEngineStamp.cmake
file(GLOB_RECURSE _files
        "${FRIGGA_SOURCE}/include/Frigga/*"
        "${FRIGGA_SOURCE}/src/Frigga/*")
list(APPEND _files
        "${FRIGGA_SOURCE}/CMakeLists.txt"
        "${FRIGGA_SOURCE}/cmake/FriggaDependencies.cmake"
        "${FRIGGA_SOURCE}/cmake/FriggaModules.cmake"
        "${FRIGGA_SOURCE}/cmake/FriggaToolchain.cmake")
list(SORT _files)
set(_digest "")
foreach (_file IN LISTS _files)
    file(SHA256 "${_file}" _hash)
    file(RELATIVE_PATH _relative "${FRIGGA_SOURCE}" "${_file}")
    string(APPEND _digest "${_relative} ${_hash}\n")
endforeach ()
string(SHA256 _stamp "${_digest}")

# Left untouched when nothing changed.
set(_previous "")
if (EXISTS "${FRIGGA_STAMP}")
    file(READ "${FRIGGA_STAMP}" _previous)
endif ()
if (NOT _previous STREQUAL _stamp)
    file(WRITE "${FRIGGA_STAMP}" "${_stamp}")
endif ()
