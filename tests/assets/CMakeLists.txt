# Explicit opt-in targets: no tests are built or run by a normal engine build.
add_library(UGEAssetTestPlugin SHARED EXCLUDE_FROM_ALL TestAssetPlugin.cpp)
target_link_libraries(UGEAssetTestPlugin PRIVATE UGECore)
set_target_properties(UGEAssetTestPlugin PROPERTIES PREFIX "" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/asset-tests")

add_executable(uge_asset_tests EXCLUDE_FROM_ALL AssetTests.cpp
    "${PROJECT_SOURCE_DIR}/source/Application/ConfigLoader.cpp")
target_include_directories(uge_asset_tests PRIVATE "${PROJECT_SOURCE_DIR}/source/Application")
target_link_libraries(uge_asset_tests PRIVATE UGECore)
set_target_properties(uge_asset_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/asset-tests")
add_dependencies(uge_asset_tests UGEAssetTestPlugin)
add_custom_command(TARGET uge_asset_tests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:UGECore> $<TARGET_FILE:SDL3::SDL3>
        $<TARGET_FILE_DIR:uge_asset_tests>)
