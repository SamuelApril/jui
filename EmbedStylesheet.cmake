include_guard(GLOBAL)

# Keep JSS as source and embed it as a counted string for C and C++ callers.
# `source` may be a list: the files are joined in order into one sheet, so a
# theme's :root tokens can serve the rules in the files that follow it.
function(jui_embed_stylesheet target source symbol)
    set(jui_style_source "")
    foreach(file IN LISTS source)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
        file(READ "${file}" part)
        string(APPEND jui_style_source "${part}\n")
    endforeach()
    string(REPLACE "\\" "\\\\" jui_style_source "${jui_style_source}")
    string(REPLACE "\"" "\\\"" jui_style_source "${jui_style_source}")
    string(REPLACE "\r" "" jui_style_source "${jui_style_source}")
    string(REPLACE "\n" "\\n\"\n\"" jui_style_source "${jui_style_source}")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${symbol}.h"
        CONTENT "/* Generated from JSS. */\nstatic const char @symbol@[] =\n\"@jui_style_source@\";\n" @ONLY)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endfunction()
