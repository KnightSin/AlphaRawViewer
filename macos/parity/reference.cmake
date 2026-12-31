# Runs only in the out-of-tree CI reference build. Wait for the stock c2ui target.
function(add_alpha_reference)
  add_executable(ui_reference "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/reference.cpp")
  c2_target(ui_reference)
  target_include_directories(ui_reference PRIVATE "${CMAKE_SOURCE_DIR}/tests")
  target_link_libraries(ui_reference PRIVATE c2ui windowscodecs)
endfunction()
cmake_language(DEFER CALL add_alpha_reference)
