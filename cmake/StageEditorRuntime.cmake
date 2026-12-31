# Makes a staged Linux Editor package relocatable: the binaries still carry the RUNPATH of the
# build tree they came from, which does not exist on the machine that downloads them.
#
#   cmake -DFRIGGA_PACKAGE=<dir holding Editor and Sdk/> -P StageEditorRuntime.cmake

set(_lib_dir "${FRIGGA_PACKAGE}/Sdk/lib")

# Libraries NEED the soname, and the SDK holds no symlink for it.
file(COPY_FILE "${_lib_dir}/libSDL3.so" "${_lib_dir}/libSDL3.so.0")
if (EXISTS "${_lib_dir}/shipping/libSDL3.so")
    file(COPY_FILE "${_lib_dir}/shipping/libSDL3.so" "${_lib_dir}/shipping/libSDL3.so.0")
endif ()

function(frigga_set_runpath file runpath)
    file(READ_ELF "${file}" RUNPATH _old)
    # A library without a RUNPATH needs no sibling.
    if (_old)
        file(RPATH_SET FILE "${file}" NEW_RPATH "${runpath}")
    endif ()
endfunction()

frigga_set_runpath("${FRIGGA_PACKAGE}/Editor" "$ORIGIN/Sdk/lib")
file(GLOB _libraries "${_lib_dir}/*.so" "${_lib_dir}/shipping/*.so")
foreach (_library IN LISTS _libraries)
    frigga_set_runpath("${_library}" "$ORIGIN")
endforeach ()
