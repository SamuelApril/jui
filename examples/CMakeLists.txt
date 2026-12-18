include("${CMAKE_CURRENT_LIST_DIR}/../EmbedStylesheet.cmake")

# The standalone calculator and its fixture exercise the same C declarations.
add_library(JuicerJuiCalculatorView STATIC calculator/Calculator.c)
jui_embed_stylesheet(JuicerJuiCalculatorView "${CMAKE_CURRENT_SOURCE_DIR}/calculator/calculator.jss" jui_calculator_jss)
target_include_directories(JuicerJuiCalculatorView PUBLIC calculator)
target_link_libraries(JuicerJuiCalculatorView PUBLIC JUI::NativeUI)
target_compile_features(JuicerJuiCalculatorView PRIVATE c_std_11)
if(MSVC)
    target_compile_options(JuicerJuiCalculatorView PRIVATE /utf-8)
endif()
set_target_properties(JuicerJuiCalculatorView PROPERTIES AUTOMOC OFF C_EXTENSIONS OFF)

add_executable(JuicerJuiCalculator calculator/main.c)
target_link_libraries(JuicerJuiCalculator PRIVATE JuicerJuiCalculatorView)
set_target_properties(JuicerJuiCalculator PROPERTIES AUTOMOC OFF)
install(TARGETS JuicerJuiCalculator RUNTIME DESTINATION . COMPONENT Calculator)

# A C++ program uses the same header and framework target as the C calculator.
add_executable(JuicerJuiPreferences preferences/main.cpp)
jui_embed_stylesheet(JuicerJuiPreferences "${CMAKE_CURRENT_SOURCE_DIR}/preferences/preferences.jss" jui_preferences_jss)
target_compile_features(JuicerJuiPreferences PRIVATE cxx_std_17)
target_link_libraries(JuicerJuiPreferences PRIVATE JUI::NativeUI)
set_target_properties(JuicerJuiPreferences PROPERTIES AUTOMOC OFF CXX_EXTENSIONS OFF)
install(TARGETS JuicerJuiPreferences RUNTIME DESTINATION . COMPONENT Preferences)
configure_file(preferences/preferences.jss "${CMAKE_BINARY_DIR}/preferences.jss" COPYONLY)
install(FILES preferences/preferences.jss DESTINATION . COMPONENT Preferences)

# Copy-paste starters: one file each, no build helpers needed.
foreach(starter hello form todo draw)
    add_executable(JuiExample_${starter} ${starter}/main.c)
    target_compile_features(JuiExample_${starter} PRIVATE c_std_11)
    target_link_libraries(JuiExample_${starter} PRIVATE JUI::NativeUI)
    set_target_properties(JuiExample_${starter} PROPERTIES OUTPUT_NAME jui-${starter})
endforeach()
add_executable(JuiExample_tabs tabs/main.cpp)
target_compile_features(JuiExample_tabs PRIVATE cxx_std_17)
target_link_libraries(JuiExample_tabs PRIVATE JUI::NativeUI)
set_target_properties(JuiExample_tabs PROPERTIES OUTPUT_NAME jui-tabs)
