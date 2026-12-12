# Development diagnostics shared by the AI applications (see ai_debug.h).
# ai_debug(<target>) adds the header; -DAI_DEBUG=ON also enables the switches.
option(AI_DEBUG "Honour development-only diagnostic environment variables" OFF)
function(ai_debug target)
  target_include_directories(${target} PRIVATE "${AI_SOURCE_ROOT}/common/debug")
  if(AI_DEBUG)
    target_compile_definitions(${target} PRIVATE AI_DEBUG=1)
  endif()
endfunction()
