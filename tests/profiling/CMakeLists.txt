# Standalone, explicit checks. Normal builds neither build nor run these targets.
set(PROFILING_SOURCE "${PROJECT_SOURCE_DIR}/source/UGECore/Private/Profiling/FrameProfiler.cpp")
set(APP_SOURCE "${PROJECT_SOURCE_DIR}/source/UGECore/Private/UGEApplication.cpp")
set(OVERLAY_SOURCE "${PROJECT_SOURCE_DIR}/source/UGECore/Private/Profiling/ProfilingOverlay.cpp")
set(SDL_SOURCE "${PROJECT_SOURCE_DIR}/source/UGECore/Private/Layers/SDLLayer.cpp")

add_executable(uge_profiling_tests EXCLUDE_FROM_ALL FrameProfilerTests.cpp "${PROFILING_SOURCE}" "${OVERLAY_SOURCE}")
target_link_libraries(uge_profiling_tests PRIVATE UGECore)
target_include_directories(uge_profiling_tests PRIVATE "${PROJECT_SOURCE_DIR}/source/UGECore/Private")
target_compile_definitions(uge_profiling_tests PRIVATE UGE_ENABLE_PROFILING=1)

add_executable(uge_layer_entry_tests EXCLUDE_FROM_ALL LayerEntryTests.cpp "${PROFILING_SOURCE}")
target_link_libraries(uge_layer_entry_tests PRIVATE UGECore)
target_include_directories(uge_layer_entry_tests PRIVATE "${PROJECT_SOURCE_DIR}/source/UGECore/Private")
target_compile_definitions(uge_layer_entry_tests PRIVATE UGE_ENABLE_PROFILING=0)

# Compile the actual main loop in both configurations without changing CLion's
# selected cache option or linking a second application implementation into tests.
foreach(MODE IN ITEMS enabled disabled)
    add_library(uge_profiling_${MODE}_compile OBJECT EXCLUDE_FROM_ALL "${APP_SOURCE}")
    target_link_libraries(uge_profiling_${MODE}_compile PRIVATE UGECore)
    target_compile_definitions(uge_profiling_${MODE}_compile PRIVATE
        UGE_ENABLE_PROFILING=$<STREQUAL:${MODE},enabled>)
    if(MODE STREQUAL disabled)
        target_sources(uge_profiling_${MODE}_compile PRIVATE "${SDL_SOURCE}")
    endif()
endforeach()

add_executable(uge_profiling_overlay_smoke EXCLUDE_FROM_ALL ProfilingOverlaySmoke.cpp
    "${OVERLAY_SOURCE}" "${SDL_SOURCE}" "${PROFILING_SOURCE}")
target_link_libraries(uge_profiling_overlay_smoke PRIVATE UGECore)
target_include_directories(uge_profiling_overlay_smoke PRIVATE "${PROJECT_SOURCE_DIR}/source/UGECore/Private")
target_compile_definitions(uge_profiling_overlay_smoke PRIVATE UGE_ENABLE_PROFILING=1)

foreach(TEST_TARGET IN ITEMS uge_profiling_tests uge_layer_entry_tests uge_profiling_overlay_smoke)
    set_target_properties(${TEST_TARGET} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/profiling-tests")
    add_custom_command(TARGET ${TEST_TARGET} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:UGECore> $<TARGET_FILE:SDL3::SDL3>
            $<TARGET_FILE_DIR:${TEST_TARGET}>)
endforeach()

add_custom_target(uge_profiling_checks DEPENDS uge_profiling_tests uge_layer_entry_tests
    uge_profiling_enabled_compile uge_profiling_disabled_compile uge_profiling_overlay_smoke)
