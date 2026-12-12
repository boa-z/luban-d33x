cmake_minimum_required(VERSION 3.16)
project(fr-face-recognition LANGUAGES C)
set(AI_SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." CACHE PATH "AI source owner (source/artinchip/ai); override for SDK output/build copies")
# Camera/display framework, media topology, worker client, preprocessing and the
# AI_DEBUG switch come from the common AI sources (source/artinchip/ai/common).
include("${AI_SOURCE_ROOT}/common/application.cmake")
set(F "${AI_SOURCE_ROOT}/common/face")
set(FR_SOURCES
    app/fr_main.c
    inference/face_e2e.c
    recognition/face_track.c
    recognition/face_identity.c
    recognition/face_recognition_queue.c
    storage/face_gallery.c
    storage/face_storage.c
    display/face_osd.c
    control/face_control.c
    "${F}/face_e2e_core.c"
    "${F}/face_artvg.c")
set_source_files_properties(${FR_SOURCES} control/frctl.c PROPERTIES COMPILE_FLAGS "-Wextra -Werror")
ai_video_target(fr-face-recognition FR ${FR_SOURCES} "${W}/persistent_client.c")
target_include_directories(fr-face-recognition PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${F}")
target_compile_options(fr-face-recognition PRIVATE -O2)
find_path(ARTVG_INCLUDE artvg.h REQUIRED)
find_library(ARTVG_LIBRARY artvg REQUIRED)
target_include_directories(fr-face-recognition PRIVATE "${ARTVG_INCLUDE}")
target_link_libraries(fr-face-recognition PRIVATE "${ARTVG_LIBRARY}")
set_target_properties(fr-face-recognition PROPERTIES INSTALL_RPATH "${CMAKE_INSTALL_PREFIX}/lib")

add_executable(frctl control/frctl.c)
target_include_directories(frctl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_options(frctl PRIVATE -Wall -O2)
install(TARGETS frctl RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

ai_assets(yunet_worker yunet.bm sface_worker sface.bm)
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/licenses"
        RENAME Application-LICENSE.txt)
ai_start_script(fr-start fr-face-recognition)
