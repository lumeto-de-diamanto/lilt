# Reuse the pinned ImGui binary encoder. SDL already decodes BMP, including RLE;
# the application needs neither an image library nor installed runtime assets.
execute_process(
  COMMAND "${ENCODER}" -u8 -nocompress "${INPUT}" LiltIcon
  RESULT_VARIABLE result
  OUTPUT_FILE "${OUTPUT}.tmp"
  ERROR_VARIABLE error)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "Cannot embed the application icon: ${error}")
endif()
file(RENAME "${OUTPUT}.tmp" "${OUTPUT}")
