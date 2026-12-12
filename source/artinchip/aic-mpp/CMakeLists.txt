cmake_minimum_required(VERSION 3.0 FATAL_ERROR)

project(aic-mpp LANGUAGES C CXX)

# include directory
include_directories(include)
include_directories(base/include)

include_directories(BEFORE ${RTSP_INCLUDE}BasicUsageEnvironment)
include_directories(BEFORE ${RTSP_INCLUDE}groupsock)
include_directories(BEFORE ${RTSP_INCLUDE}liveMedia)
include_directories(BEFORE ${RTSP_INCLUDE}UsageEnvironment)

# MPP_VERSION_TAG is owned by base/include/mpp_version.h and is never touched
# here: it is the released version of the SDK, a hand-maintained label.
# The branch/commit/date only describe the build itself, so they are taken from
# the git tree, or from .commit when .git is gone (tools/scripts/release_sdk.py
# deletes .git and writes .commit with the commit id it released). Without
# either of them the header values are used.
execute_process(COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --short=8 HEAD
		OUTPUT_VARIABLE MPP_VERSION_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if (MPP_VERSION_COMMIT)
	execute_process(COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --abbrev-ref HEAD
			OUTPUT_VARIABLE MPP_VERSION_BRANCH OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
	# "HEAD" means the build is not on any branch, e.g. in CI
	if (MPP_VERSION_BRANCH STREQUAL "HEAD")
		set(MPP_VERSION_BRANCH "detached")
	endif()
	execute_process(COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" log -1 --date=short --format=%cd
			OUTPUT_VARIABLE MPP_VERSION_DATE OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
elseif (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.commit")
	# Released tree: no git anymore, .commit holds the commit id that was
	# packaged; its file date tells when the package was produced.
	file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/.commit" MPP_VERSION_COMMIT LIMIT_COUNT 1)
	if (MPP_VERSION_COMMIT)
		string(SUBSTRING "${MPP_VERSION_COMMIT}" 0 8 MPP_VERSION_COMMIT)
		set(MPP_VERSION_BRANCH "release")
		file(TIMESTAMP "${CMAKE_CURRENT_SOURCE_DIR}/.commit" MPP_VERSION_DATE "%Y-%m-%d" UTC)
	endif()
endif()

if (MPP_VERSION_COMMIT)
	add_definitions(-DMPP_VERSION_BRANCH="${MPP_VERSION_BRANCH}"
			-DMPP_VERSION_DATE="${MPP_VERSION_DATE}"
			-DMPP_VERSION_COMMIT="${MPP_VERSION_COMMIT}")
	message(STATUS "aic-mpp build: ${MPP_VERSION_BRANCH} ${MPP_VERSION_COMMIT} ${MPP_VERSION_DATE}")
endif()

# Suppress cmake unused warning
set(ignore ${BUILD_DOC}	${BUILD_DOCS} ${BUILD_EXAMPLE} ${BUILD_EXAMPLES}
	${BUILD_SHARED_LIBS}${BUILD_TEST}${BUILD_TESTING}${BUILD_TESTS})

# ${ARCH} pass from package/artinchip/aic-mpp/aic-mpp.mk
if ( ${ARCH} STREQUAL "RISCV")
	add_definitions(-DARCH_RISCV)
endif()

# DRM headers live in ${CMAKE_SYSROOT}/usr/include/drm on the target side, and
# xf86drm.h includes <drm.h>, so the directory has to be searched explicitly.
# Never hardcode "/usr/include/drm" here: --sysroot does not re-root -I paths,
# so an absolute host path would silently mix build-host headers into the
# cross compilation (and toolchain-wrapper flags it as an unsafe path).
# CMAKE_SYSROOT is empty for native builds, where /usr/include/drm is correct.
set(DRM_INCLUDE_DIR "${CMAKE_SYSROOT}/usr/include/drm")

if (RENDER_DRM_BACKEND)
	add_definitions(-DRENDER_DRM_BACKEND)
endif()

if (RENDER_MPP_DISP_BACKEND)
	add_definitions(-DRENDER_MPP_DISP_BACKEND)
endif()

# Add compile option
add_compile_options(-fPIC)

# Debug -Wall -w
# -O0 build, kept for the A/B against the -O2 one below
#set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O0 -g -Wall -Werror")

# Release
#set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O3")
#add_definitions(-DNDEBUG)

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -Wall -Werror -fno-strict-aliasing -Wno-maybe-uninitialized")
add_definitions(-DDEBUG)

if (LINUX_VERSION_6)
	add_definitions(-DLINUX_VERSION_6)
else()
	add_definitions(-DAIC_VE_DRV_V10)
endif()

# Install
# install directories
if(NOT CMAKE_INSTALL_PREFIX)
	message(FATAL_ERROR "ERROR: CMAKE_INSTALL_PREFIX is not defined.")
endif()
include(GNUInstallDirs)

if (MPEG12_DECODER)
	add_definitions(-DMPEG12_DECODER)
endif()

if (MPEG4_DECODER)
	add_definitions(-DMPEG4_DECODER)
endif()

# sub base
add_subdirectory(base)

# sub ve
add_subdirectory(ve)

# sub disp
if(MPP_DISP)
	add_subdirectory(disp)
endif()

# sub ge / artvg: Kconfig choice
if (MPP_ARTVG)
	add_subdirectory(artvg)
elseif (MPP_GE)
	add_subdirectory(ge)
endif()

# sub mpp_test
if (MPP_TEST)
	add_subdirectory(mpp_test)
endif()

# sub middle_media
if (MIDDLEWARE)
	add_subdirectory(middle_media)
endif()

if(DEFINED CMAKE_INSTALL_FULL_LIBDIR)
	install(FILES include/mpp_dec_type.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES include/mpp_decoder.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES include/mpp_ge.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES include/mpp_disp.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES include/artvg.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES include/dma_allocator.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES include/frame_allocator.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES base/include/mpp_comm.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES base/include/mpp_log.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/player/include/aic_player.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/player/include/aic_thumbnail.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/recorder/include/aic_recorder.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/mini_audio_player/mini_audio_player.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/audio_decoder/include/aic_audio_decoder.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/audio_encoder/include/aic_audio_encoder.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/base/include/audio_frame_manager.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/base/include/audio_packet_manager.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/base/include/aic_parser.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/base/include/aic_stream.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/base/include/aic_storage.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/base/include/aic_video_process.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/base/include/aic_video_in.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/base/include/aic_render.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
	install(FILES middle_media/base/include/aic_middle_media_common.h DESTINATION "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
endif()
