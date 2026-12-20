# Whole-plugin tests.  StMbPluginTests [--list] [--only a,b] [--snapshot <dir> [--shot text]]  (see Harness.h)
# Links the plugin's shared-code library, so it exercises the real processor. Every tests/*.cpp is compiled in.
juce_add_console_app(StMbPluginTests PRODUCT_NAME "StMbPluginTests")
file(GLOB STMB_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/*.cpp" "${CMAKE_CURRENT_LIST_DIR}/*.h")
target_sources(StMbPluginTests PRIVATE ${STMB_TEST_SOURCES})
target_compile_features(StMbPluginTests PRIVATE cxx_std_20)
target_link_libraries(StMbPluginTests PRIVATE STMB)
target_include_directories(StMbPluginTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../Source")
target_include_directories(StMbPluginTests PRIVATE $<TARGET_PROPERTY:STMB,INCLUDE_DIRECTORIES>)
# the plug-in's definitions, except the one the console app sets itself
target_compile_definitions(StMbPluginTests PRIVATE
    $<FILTER:$<TARGET_PROPERTY:STMB,COMPILE_DEFINITIONS>,EXCLUDE,^JUCE_STANDALONE_APPLICATION>
    $<FILTER:$<TARGET_PROPERTY:STMB,INTERFACE_COMPILE_DEFINITIONS>,EXCLUDE,^JUCE_STANDALONE_APPLICATION>)
if(APPLE)
    target_link_libraries(StMbPluginTests PRIVATE "-framework AudioToolbox")
endif()
