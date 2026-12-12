# OpenCV NV16 preprocessing shared by the AI applications.
# ai_preprocess(<target>) adds the module and defines AI_PREPROCESS_OPENCV;
# with -DAI_PREPROCESS_OPENCV=OFF the applications keep their scalar C path.
option(AI_PREPROCESS_OPENCV "Use OpenCV for NV16 resize/warp/colour preprocessing" ON)
if(AI_PREPROCESS_OPENCV)
  enable_language(CXX)
  set(CMAKE_CXX_STANDARD 17)
  find_path(AI_OPENCV_INCLUDE opencv2/imgproc.hpp PATH_SUFFIXES opencv5 REQUIRED)
  find_library(AI_OPENCV_CORE opencv_core REQUIRED)
  find_library(AI_OPENCV_IMGPROC opencv_imgproc REQUIRED)
endif()
function(ai_preprocess target)
  if(AI_PREPROCESS_OPENCV)
    target_sources(${target} PRIVATE "${AI_SOURCE_ROOT}/common/preprocess/ai_preprocess.cpp")
    target_include_directories(${target} PRIVATE "${AI_SOURCE_ROOT}/common/preprocess" "${AI_OPENCV_INCLUDE}")
    target_compile_definitions(${target} PRIVATE AI_PREPROCESS_OPENCV=1)
    target_link_libraries(${target} PRIVATE ${AI_OPENCV_IMGPROC} ${AI_OPENCV_CORE})
  endif()
endfunction()
