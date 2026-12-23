# Use Dear ImGui's pinned encoder; no Python or host font installation is needed.
file(WRITE "${OUTPUT}.tmp" "// Generated from assets/fonts; do not edit.\n")
foreach(font IN ITEMS Lato-Regular Lato-Bold)
  string(REPLACE "-" "_" symbol "${font}")
  execute_process(
    COMMAND "${ENCODER}" -u8 "${FONT_DIR}/${font}.ttf" "${symbol}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE data
    ERROR_VARIABLE error)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "Cannot embed ${font}: ${error}")
  endif()
  file(APPEND "${OUTPUT}.tmp" "${data}\n")
endforeach()
file(RENAME "${OUTPUT}.tmp" "${OUTPUT}")
