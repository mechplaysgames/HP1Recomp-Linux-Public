# The Sorcerer's Stone launcher, on top of recomp-ui. The linker sends calls for
# its front page to hp1_launcher.cpp, which can still call the original.
target_sources(psx-runtime PRIVATE "${CMAKE_CURRENT_LIST_DIR}/hp1_launcher.cpp")
target_link_options(psx-runtime PRIVATE
    "LINKER:--wrap=launcher_backend_run"
    "LINKER:--wrap=launcher_platform_present")
add_custom_command(TARGET psx-runtime POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_LIST_DIR}/assets"
        "$<TARGET_FILE_DIR:psx-runtime>/assets/hp1"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_LIST_DIR}/hall.frag"
        "$<TARGET_FILE_DIR:psx-runtime>/assets/hp1/hall.frag"
    COMMENT "Staging the launcher's pictures and fonts"
    VERBATIM)
