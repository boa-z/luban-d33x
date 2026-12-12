cmake_minimum_required(VERSION 3.0 FATAL_ERROR)

# project name
project(lvgl-ui)

# set demo folder
set(DEMO_FOLDER aic_demo)

set(LVGL_DEMO_NAME "base_demo" CACHE STRING
    "Demo application directory under aic_demo/")
if(NOT LVGL_DEMO_NAME)
    set(LVGL_DEMO_NAME "base_demo")
endif()

set(APP_FOLDER ${DEMO_FOLDER}/${LVGL_DEMO_NAME})
if(NOT IS_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/${APP_FOLDER})
    message(WARNING "LVGL demo ${APP_FOLDER} not found, using base_demo")
    set(LVGL_DEMO_NAME "base_demo")
    set(APP_FOLDER ${DEMO_FOLDER}/${LVGL_DEMO_NAME})
endif()

if(NOT IS_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/${APP_FOLDER})
    message(FATAL_ERROR "LVGL demo directory not found: ${APP_FOLDER}")
endif()

if(DEFINED LVGL_MULTI_DISPLAY AND "${LVGL_MULTI_DISPLAY}" STREQUAL "yes")
    if(NOT DEFINED LVGL_DISP0_LAYER)
        set(LVGL_DISP0_LAYER 2)
    endif()
    if(NOT DEFINED LVGL_DISP1_LAYER)
        set(LVGL_DISP1_LAYER 0)
    endif()

    add_definitions(
        -DLVGL_MULTI_DISPLAY=1
        -DLVGL_DISP0_LAYER=${LVGL_DISP0_LAYER}
        -DLVGL_DISP1_LAYER=${LVGL_DISP1_LAYER})
endif()


if (APP_FOLDER STREQUAL aic_demo/dashcam_demo)
    add_definitions(-DLV_DASHCAM_DEMO=1)
endif()

if (APP_FOLDER STREQUAL aic_demo/demo_hub)
    file(GLOB_RECURSE DEMO_HUB_FILES ${CMAKE_CURRENT_SOURCE_DIR}/${APP_FOLDER}/*)
    foreach (f ${DEMO_HUB_FILES})
        get_filename_component(d ${f} DIRECTORY)
        list(APPEND DEMO_HUB_INCLUDE_DIRS ${d})
    endforeach()
    list(APPEND DEMO_HUB_INCLUDE_DIRS
        ${CMAKE_CURRENT_SOURCE_DIR}/${APP_FOLDER}/app
        ${CMAKE_CURRENT_SOURCE_DIR}/${APP_FOLDER}/app/common)
    list(REMOVE_DUPLICATES DEMO_HUB_INCLUDE_DIRS)
    include_directories(BEFORE ${DEMO_HUB_INCLUDE_DIRS})
endif()

# set LVGL lib path
set(LVGL_LIB_PATH lvgl_v8)

if("${LVGL_V_9}" STREQUAL "yes" AND "${LVGL_V_9_1}" STREQUAL "")
    set(LVGL_V_9_1 "yes")
endif()
if("${LVGL_V_9_1}" STREQUAL "")
    set(LVGL_V_9_1 "no")
endif()

if(DEFINED LVGL_V_8)
    if(${LVGL_V_8} STREQUAL "yes")
        set(LVGL_LIB_PATH lvgl_v8)
    endif()
endif()

if(DEFINED LVGL_V_9_1)
    if(${LVGL_V_9_1} STREQUAL "yes")
        set(LVGL_LIB_PATH lvgl_v9/v9_1)
    endif()
endif()

# V9.6 uses the ArtVG line: MPP_DISP/ArtVG drivers and its own lv_conf.h
set(USE_LVGL_V9_6 FALSE)
if(DEFINED LVGL_V_9_6)
    if(${LVGL_V_9_6} STREQUAL "yes")
        set(LVGL_LIB_PATH lvgl_v9/v9_6)
        set(USE_LVGL_V9_6 TRUE)
        set(LV_BUILD_INSTALL ON CACHE BOOL "Install LVGL libraries" FORCE)
    endif()
endif()

# the v9 trees share the driver sources kept in lvgl_v9/common
set(USE_LVGL_V9 FALSE)
if(USE_LVGL_V9_6 OR "${LVGL_V_9_1}" STREQUAL "yes")
    set(USE_LVGL_V9 TRUE)
    set(LVGL_V9_COMMON ${CMAKE_CURRENT_SOURCE_DIR}/lvgl_v9/common)
endif()

# set app out put name
set(APP_OUT_NAME test_lvgl)

# Suppress cmake unused warning
set(ignore ${BUILD_DOC} ${BUILD_DOCS} ${BUILD_EXAMPLE} ${BUILD_EXAMPLES}
    ${BUILD_SHARED_LIBS}${BUILD_TEST}${BUILD_TESTING}${BUILD_TESTS})

# Add compile option
add_compile_options(-Wall)

add_link_options(-Wl,--as-needed)

add_definitions(-DLV_USE_CONF_CUSTOM)

if(DEFINED BUILD_DIR)
    message(NOTICE ${BUILD_DIR})
endif()

# set custom config path, used by lvgl library
set(LV_CONF_CUSTOM_PATH ${CMAKE_CURRENT_SOURCE_DIR}/${APP_FOLDER})

# check install directories
if(NOT CMAKE_INSTALL_PREFIX)
    message(FATAL_ERROR "ERROR: CMAKE_INSTALL_PREFIX is not defined.")
endif()
include(GNUInstallDirs)

### build lvgl library
set(LV_THORVG_ON FALSE)
if(DEFINED LVGL_THORVG AND "${LVGL_THORVG}" STREQUAL "yes")
    set(LV_THORVG_ON TRUE)
endif()
set(LV_LOTTIE_ON FALSE)
if(LV_THORVG_ON AND DEFINED LVGL_LOTTIE AND "${LVGL_LOTTIE}" STREQUAL "yes")
    set(LV_LOTTIE_ON TRUE)
endif()

if(LV_THORVG_ON)
    set(CONFIG_LV_USE_THORVG ON CACHE BOOL "" FORCE)
    set(CONFIG_LV_USE_THORVG_INTERNAL ON CACHE BOOL "" FORCE)
    add_definitions(-DCONFIG_LV_USE_THORVG=1
                    -DCONFIG_LV_USE_VECTOR_GRAPHIC=1
                    -DCONFIG_LV_USE_SVG=1)
    if(LV_LOTTIE_ON)
        add_definitions(-DCONFIG_LV_USE_LOTTIE=1)
    endif()
else()
    set(CONFIG_LV_USE_THORVG OFF CACHE BOOL "" FORCE)
    set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
endif()

if(USE_LVGL_V9_6)
    set(LV_BUILD_CONF_PATH ${CMAKE_CURRENT_SOURCE_DIR}/${LVGL_LIB_PATH}/lv_conf.h CACHE PATH "" FORCE)
    include_directories(BEFORE ${CMAKE_CURRENT_SOURCE_DIR}/${APP_FOLDER})
endif()

if(APP_FOLDER STREQUAL aic_demo/base_demo)
    set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
    set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
endif()

add_subdirectory(${LVGL_LIB_PATH}/lvgl)

if(USE_LVGL_V9)
    # v9_1's lvgl library includes lv_mpp_dec.h from the common layer
    target_include_directories(lvgl PRIVATE ${LVGL_V9_COMMON})
endif()

if(USE_LVGL_V9_6)
    target_include_directories(lvgl PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/${LVGL_LIB_PATH}/lv_drivers/drm/lv_artvg)
endif()

option(BUILD_LYRICS_LIBS "Build lyrics_effect library" OFF)
option(BUILD_RELEASE_LIBS "Release lyrics_effect library" OFF)

### build aic widget library
add_subdirectory(aic_widgets)

# lvgl HAL source
set(LVGL_DRIVER_PATH fbdev)

if(DEFINED LVGL_FBDEV)
    if((${LVGL_FBDEV} STREQUAL "yes") AND (${LVGL_V_9_1} STREQUAL "yes"))
        set(LVGL_DRIVER_PATH fbdev)
    else()
        set(LVGL_DRIVER_PATH )
    endif()
endif()

set(DRM_ENABLED 0)

if(DEFINED LVGL_DRM)
    if(${LVGL_DRM} STREQUAL "yes")
        set(LVGL_DRIVER_PATH drm)
        # Default DRM backend to libdrm if not specified
        if(NOT DEFINED DRM_BACKEND)
            set(DRM_BACKEND "libdrm")
        endif()
        set(DRM_ENABLED 1)
    endif()
endif()

if(USE_LVGL_V9)
    add_definitions(-DUSE_DRM=${DRM_ENABLED})
endif()

set(LVGL_HAL ${CMAKE_CURRENT_SOURCE_DIR}/${LVGL_LIB_PATH}/lv_drivers/${LVGL_DRIVER_PATH})

file(GLOB_RECURSE DRIVER_SOURCE_FILES
    ${LVGL_HAL}/*.c
    ${LVGL_HAL}/*.cpp)

if(USE_LVGL_V9)
    file(GLOB_RECURSE LVGL_V9_COMMON_SOURCE_FILES
        ${LVGL_V9_COMMON}/*.c)
    list(APPEND DRIVER_SOURCE_FILES ${LVGL_V9_COMMON_SOURCE_FILES})
endif()

if("${LVGL_V_9_1}" STREQUAL "yes" AND NOT USE_LVGL_V9_6)
    file(GLOB GE2D_COMMON_SOURCE_FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/${LVGL_LIB_PATH}/lv_drivers/lv_ge2d_common/*.c)
    list(APPEND DRIVER_SOURCE_FILES ${GE2D_COMMON_SOURCE_FILES})
endif()

# Exclude non-selected DRM backend sources to avoid duplicate symbols
if(DEFINED LVGL_DRM)
    if(${LVGL_DRM} STREQUAL "yes")
        if(DRM_BACKEND STREQUAL "mpp_disp")
            list(FILTER DRIVER_SOURCE_FILES EXCLUDE REGEX "drm/libdrm/")
        else()
            list(FILTER DRIVER_SOURCE_FILES EXCLUDE REGEX "drm/mpp_disp/")
        endif()
    endif()
endif()

# obtain app source file
file(GLOB_RECURSE APP_SOURCE_FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/${APP_FOLDER}/*.c)

if (APP_FOLDER STREQUAL aic_demo/aishoot_demo)
    option(ENABLE_BT_YC8628 "Enable Bluetooth YC8628 support" OFF)
    if(ENABLE_BT_YC8628)
        add_definitions(-DENABLE_BT_YC8628)
    else()
        add_definitions(-DENABLE_BT_AP2029)
    endif()
endif()

if  (NOT APP_FOLDER STREQUAL aic_demo/lv_perf)
    file(GLOB APP_SOURCE_FILES_MAIN
        ${CMAKE_CURRENT_SOURCE_DIR}/main.c)
    list(APPEND APP_SOURCE_FILES ${APP_SOURCE_FILES_MAIN})
endif()

set(APP_SOURCE_FILES ${APP_SOURCE_FILES} ${APP_SOURCE_FILES_MAIN} ${DRIVER_SOURCE_FILES})

# set include path
set(INCLUDE_PATH
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/${APP_FOLDER}
    ${CMAKE_CURRENT_SOURCE_DIR}/${LVGL_LIB_PATH}
    ${LVGL_HAL}
    ${LVGL_HAL}/${DRM_BACKEND}
)

if(USE_LVGL_V9)
    list(APPEND INCLUDE_PATH ${LVGL_V9_COMMON})
endif()

if("${LVGL_V_9_1}" STREQUAL "yes" AND NOT USE_LVGL_V9_6)
    list(APPEND INCLUDE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/${LVGL_LIB_PATH}/lv_drivers/lv_ge2d_common)
endif()

if(USE_LVGL_V9_6)
    if(DEFINED LVGL_DRM AND ${LVGL_DRM} STREQUAL "yes")
        list(APPEND INCLUDE_PATH ${LVGL_HAL}/lv_artvg)
    endif()
endif()

add_executable(${APP_OUT_NAME} ${APP_SOURCE_FILES})
target_link_libraries(${APP_OUT_NAME} lvgl)
if(TARGET lvgl_examples)
    target_link_libraries(${APP_OUT_NAME} lvgl_examples)
endif()
if(TARGET lvgl_demos)
    target_link_libraries(${APP_OUT_NAME} lvgl_demos)
endif()

if(LV_THORVG_ON)
    if(TARGET lvgl_thorvg)
        target_link_libraries(${APP_OUT_NAME} lvgl_thorvg)
    endif()
endif()

target_link_libraries(${APP_OUT_NAME} aic_widgets)

if(DEFINED LVGL_V_9_1)
    if(${LVGL_V_9_1} STREQUAL "yes" AND BUILD_LYRICS_LIBS)
        if(BUILD_RELEASE_LIBS)
            link_directories(${CMAKE_CURRENT_SOURCE_DIR}/aic_widgets/lyrics_effect)
        endif()
        target_link_libraries(${APP_OUT_NAME} lyrics_effect)
    endif()
endif()

if(USE_LVGL_V9_6)
    if(BUILD_LYRICS_LIBS)
        if(BUILD_RELEASE_LIBS)
            link_directories(${CMAKE_CURRENT_SOURCE_DIR}/aic_widgets/lyrics_effect)
        endif()
        target_link_libraries(${APP_OUT_NAME} lyrics_effect)
    endif()
endif()

if (APP_FOLDER STREQUAL aic_demo/aishoot_demo)
    target_link_libraries(${APP_OUT_NAME} tffcastserver native tffmediaplayer)
else()
    target_link_libraries(${APP_OUT_NAME} media_player media_thumbnail)
endif()
target_link_libraries(${APP_OUT_NAME} m)
if(USE_LVGL_V9_6)
    # v9.5+ trees draw with the artvg engine; mpp_ge still backs aic_canvas
    target_link_libraries(${APP_OUT_NAME} mpp_base mpp_ve artvg mpp_ge mpp_decoder)
else()
    target_link_libraries(${APP_OUT_NAME} mpp_base mpp_ve mpp_ge mpp_decoder)
endif()
if(DEFINED LVGL_DRM)
    if(${LVGL_DRM} STREQUAL "yes")
        if(DRM_BACKEND STREQUAL "mpp_disp")
            target_link_libraries(${APP_OUT_NAME} mpp_disp)
        endif()
    endif()
endif()
target_link_libraries(${APP_OUT_NAME} pthread)

if(DEFINED LVGL_DRM)
    if(${LVGL_DRM} STREQUAL "yes")
        find_library(LIBDRM libdrm.so)
        find_path(VAR xf86drm.h)

        target_link_libraries(${APP_OUT_NAME} ${LIBDRM})
        target_include_directories(${APP_OUT_NAME} PUBLIC "${VAR}/drm/")
    endif()
endif()

if (APP_FOLDER STREQUAL aic_demo/qc_test OR APP_FOLDER STREQUAL aic_demo/demo_hub)
    if(use_mirror STREQUAL "use_screen_mirror")
        target_link_libraries(${APP_OUT_NAME} LinkSupport LinkUtils MSNUtils mpp_decoder asound)
        add_definitions(-DUSE_MSNLINK)
    endif()
endif()

if (APP_FOLDER STREQUAL aic_demo/dashcam_demo)
    if(DEFINED USE_RECORDER)
        if(${USE_RECORDER} STREQUAL "yes")
            # aic_vin_* / aic_video_render_* live in libmm_base.so
            target_link_libraries(${APP_OUT_NAME} media_recorder media_player mm_base)
        endif()
    endif()
endif()

# use freetype font
if(DEFINED USE_FREETYPE)
    if(${USE_FREETYPE} STREQUAL "yes")
        target_include_directories(lvgl SYSTEM PUBLIC ${STAGING_DIR}/usr/include/freetype2/)
        if(POLICY CMP0079)
            cmake_policy(SET CMP0079 NEW)
        endif()
        target_link_libraries(lvgl PRIVATE libfreetype.so)
    endif()
endif()

# Find libts for link
if(DEFINED USE_RTP_TSLIB)
    if(${USE_RTP_TSLIB} STREQUAL "yes")
        add_definitions(-DUSE_RTP_TSLIB)
        target_link_libraries(${APP_OUT_NAME} libts.so)
    endif()
endif()

# Framebuffer cacheable
if(DEFINED USE_CACHE_FRAMEBUFFER)
    if(${USE_CACHE_FRAMEBUFFER} STREQUAL "yes")
        add_definitions(-DUSE_CACHE_FRAMEBUFFER)
    endif()
endif()

# rotation
if(DEFINED LV_DISPLAY_ROTATE_EN)
    if(${LV_DISPLAY_ROTATE_EN} STREQUAL "yes")
        add_definitions(-DLV_DISPLAY_ROTATE_EN=1)
    endif()
endif()

if(DEFINED LV_ROTATE_DEGREE_0)
    if(${LV_ROTATE_DEGREE_0} STREQUAL "yes")
        add_definitions(-DLV_ROTATE_DEGREE=0)
    endif()
endif()

if(DEFINED LV_ROTATE_DEGREE_90)
    if(${LV_ROTATE_DEGREE_90} STREQUAL "yes")
        add_definitions(-DLV_ROTATE_DEGREE=90)
    endif()
endif()

if(DEFINED LV_ROTATE_DEGREE_180)
    if(${LV_ROTATE_DEGREE_180} STREQUAL "yes")
        add_definitions(-DLV_ROTATE_DEGREE=180)
    endif()
endif()

if(DEFINED LV_ROTATE_DEGREE_270)
    if(${LV_ROTATE_DEGREE_270} STREQUAL "yes")
        add_definitions(-DLV_ROTATE_DEGREE=270)
    endif()
endif()

# add include path
target_include_directories(${APP_OUT_NAME} PRIVATE ${INCLUDE_PATH})

set_target_properties(${APP_OUT_NAME} PROPERTIES INSTALL_RPATH "/usr/local/lib")

add_definitions(-DLVGL_DIR="L:${CMAKE_INSTALL_FULL_DATAROOTDIR}/lvgl_data/")

if(DEFINED CMAKE_INSTALL_FULL_BINDIR)
    install(TARGETS ${APP_OUT_NAME} RUNTIME DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}")
endif() # CMAKE_INSTALL_FULL_BINDIR

if(DEFINED LVGL_FAST_INIT AND "${LVGL_FAST_INIT}" STREQUAL "yes")
    add_executable(lvgl-fast-init lvgl-fast-init.c)
    target_compile_options(lvgl-fast-init PRIVATE
        -ffreestanding -fno-stack-protector -fno-builtin -fno-pie -O3
        -msmall-data-limit=0)
    target_link_options(lvgl-fast-init PRIVATE
        -static -nostdlib -no-pie -Wl,--build-id=none -Wl,--no-relax -Wl,-e,_start)
    install(TARGETS lvgl-fast-init RUNTIME DESTINATION "${CMAKE_INSTALL_FULL_SBINDIR}")
endif()

if(DEFINED CMAKE_INSTALL_FULL_DATAROOTDIR)
    if (APP_FOLDER STREQUAL aic_demo/demo_hub)
        install(DIRECTORY ${APP_FOLDER}/assets/1024x600/lvgl_data/
            DESTINATION ${CMAKE_INSTALL_FULL_DATAROOTDIR}/lvgl_data)
    elseif (NOT APP_FOLDER STREQUAL aic_demo/lv_perf)
        install(DIRECTORY ${APP_FOLDER}/assets/
            DESTINATION ${CMAKE_INSTALL_FULL_DATAROOTDIR}/lvgl_data)
    endif()
endif() # CMAKE_INSTALL_FULL_DATAROOTDIR
