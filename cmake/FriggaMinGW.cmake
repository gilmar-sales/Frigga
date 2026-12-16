# atomic::wait and notify must share libstdc++'s waiter table across the host,
# engine and modules. Use the compiler's runtime, never a DLL found on PATH.
get_filename_component(_compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
set(FRIGGA_MINGW_RUNTIME)
foreach (_name IN ITEMS libstdc++-6.dll libgcc_s_seh-1.dll libmcfgthread-2.dll libwinpthread-1.dll)
    set(_dll "${_compiler_bin}/${_name}")
    if (NOT EXISTS "${_dll}")
        execute_process(COMMAND "${CMAKE_CXX_COMPILER}" "-print-file-name=${_name}"
                OUTPUT_VARIABLE _dll OUTPUT_STRIP_TRAILING_WHITESPACE)
    endif ()
    if (IS_ABSOLUTE "${_dll}" AND EXISTS "${_dll}")
        list(APPEND FRIGGA_MINGW_RUNTIME "${_dll}")
    elseif (_name MATCHES "^lib(stdc|gcc)")
        message(FATAL_ERROR "Missing ${_name} for ${CMAKE_CXX_COMPILER}")
    endif ()
endforeach ()

function(frigga_copy_mingw_runtime target)
    add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${FRIGGA_MINGW_RUNTIME} "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
endfunction()
