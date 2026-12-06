# Compile trusted application shaders ahead of time. The engine itself does
# not depend on the shader compiler. Outputs belong to the requesting target.
function(jge_dxbc_header target source name symbol profile entry)
    cmake_host_system_information(RESULT sdk_root QUERY WINDOWS_REGISTRY
        "HKLM/SOFTWARE/Microsoft/Windows Kits/Installed Roots" VALUE KitsRoot10)
    if(sdk_root)
        file(GLOB sdk_bins LIST_DIRECTORIES true "${sdk_root}/bin/10.*")
        list(SORT sdk_bins COMPARE NATURAL ORDER DESCENDING)
    endif()
    set(hints "$ENV{WindowsSdkVerBinPath}/x64"
              "$ENV{WindowsSdkDir}/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64")
    foreach(bin IN LISTS sdk_bins)
        list(APPEND hints "${bin}/x64")
    endforeach()
    find_program(JGE_FXC NAMES fxc HINTS ${hints} REQUIRED)
    set(input "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
    set(header "${CMAKE_CURRENT_BINARY_DIR}/${name}.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${JGE_FXC}" /nologo /T "${profile}" /E "${entry}"
            /Fh "${header}" /Vn "${symbol}" "${input}"
        DEPENDS "${input}" ${ARGN} VERBATIM)
    target_sources(${target} PRIVATE "${header}")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endfunction()
