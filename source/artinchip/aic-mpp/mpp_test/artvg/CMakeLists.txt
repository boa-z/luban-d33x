option(BUILD_ARTVG_TEST_BASIC "Build artvg basic tests" ON)
option(BUILD_ARTVG_TEST_EXT "Build artvg extended tests" OFF)
option(BUILD_ARTVG_TEST_GE "Build artvg ge adapter tests" OFF)
option(BUILD_ARTVG_STRESS_COMPREHENSIVE "Build artvg comprehensive stress test" ON)
option(BUILD_ARTVG_STRESS_OTHERS "Build other artvg stress tests" OFF)

add_definitions(-DDATADIR="${CMAKE_INSTALL_FULL_DATAROOTDIR}/image")

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/public)

find_library(LIBDRM libdrm.so)
find_path(VAR xf86drm.h)

file(GLOB APP_SOURCES_PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/public/*.c)
file(GLOB APP_SOURCES_PUBLIC_IMAGE ${CMAKE_CURRENT_SOURCE_DIR}/public/image_c_array/*.c)

set(APP_SOURCES)
if(BUILD_ARTVG_TEST_BASIC)
	list(APPEND APP_SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/basic_test/artvg_clear.c
		${CMAKE_CURRENT_SOURCE_DIR}/basic_test/artvg_gradient.c
		${CMAKE_CURRENT_SOURCE_DIR}/basic_test/artvg_blit.c
		${CMAKE_CURRENT_SOURCE_DIR}/basic_test/artvg_blit_blend.c
		${CMAKE_CURRENT_SOURCE_DIR}/basic_test/artvg_affine.c
		${CMAKE_CURRENT_SOURCE_DIR}/basic_test/artvg_simple_path.c
		${CMAKE_CURRENT_SOURCE_DIR}/basic_test/artvg_projective.c
		${CMAKE_CURRENT_SOURCE_DIR}/basic_test/artvg_multi_res.c
		${CMAKE_CURRENT_SOURCE_DIR}/basic_test/artvg_image_anim.c)
endif()
if(BUILD_ARTVG_TEST_EXT)
	list(APPEND APP_SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/ext_test/artvg_blit_recolor.c
		${CMAKE_CURRENT_SOURCE_DIR}/ext_test/artvg_projective_csc.c
		${CMAKE_CURRENT_SOURCE_DIR}/ext_test/artvg_csc.c
		${CMAKE_CURRENT_SOURCE_DIR}/ext_test/artvg_filter.c
		${CMAKE_CURRENT_SOURCE_DIR}/ext_test/artvg_mask.c
		${CMAKE_CURRENT_SOURCE_DIR}/ext_test/artvg_dither.c
		${CMAKE_CURRENT_SOURCE_DIR}/ext_test/artvg_threshold.c
		${CMAKE_CURRENT_SOURCE_DIR}/ext_test/artvg_vector_chain.c
		${CMAKE_CURRENT_SOURCE_DIR}/ext_test/artvg_vector_pool.c)
endif()
if(BUILD_ARTVG_TEST_GE)
	list(APPEND APP_SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/ge_test/artvg_ge_blit.c
		${CMAKE_CURRENT_SOURCE_DIR}/ge_test/artvg_ge_blend.c
		${CMAKE_CURRENT_SOURCE_DIR}/ge_test/artvg_ge_rotate.c
		${CMAKE_CURRENT_SOURCE_DIR}/ge_test/artvg_ge_fillrect_test.c)
endif()

set(STRESS_TEST_SOURCES)
if(BUILD_ARTVG_STRESS_COMPREHENSIVE)
	list(APPEND STRESS_TEST_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/stress_test/artvg_comprehensive_stress.c)
endif()
if(BUILD_ARTVG_STRESS_OTHERS)
	list(APPEND STRESS_TEST_SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/stress_test/artvg_clear_stress.c
		${CMAKE_CURRENT_SOURCE_DIR}/stress_test/artvg_blit_stress.c
		${CMAKE_CURRENT_SOURCE_DIR}/stress_test/artvg_gradient_stress.c
		${CMAKE_CURRENT_SOURCE_DIR}/stress_test/artvg_affine_stress.c
		${CMAKE_CURRENT_SOURCE_DIR}/stress_test/artvg_projective_stress.c
		${CMAKE_CURRENT_SOURCE_DIR}/stress_test/artvg_path_stress.c)
endif()
if(STRESS_TEST_SOURCES)
	set(STRESS_FRAMEWORK_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/stress_test/artvg_stress_framework.c)
	set(APP_SOURCES_ALL ${APP_SOURCES} ${STRESS_TEST_SOURCES})
else()
	set(APP_SOURCES_ALL ${APP_SOURCES})
endif()

foreach(sourcefile ${APP_SOURCES_ALL})
	file(RELATIVE_PATH filename ${CMAKE_CURRENT_SOURCE_DIR} ${sourcefile})
	string( REPLACE ".c" "" file ${filename} )
	# Get filename without path (remove directory prefix)
	get_filename_component(file ${file} NAME)
	list (APPEND bin ${file})

	# Add framework sources for stress test executables
	if(STRESS_TEST_SOURCES)
		add_executable(${file} ${filename} ${APP_SOURCES_PUBLIC} ${APP_SOURCES_PUBLIC_IMAGE} ${STRESS_FRAMEWORK_SOURCES})
	else()
		add_executable(${file} ${filename} ${APP_SOURCES_PUBLIC} ${APP_SOURCES_PUBLIC_IMAGE})
	endif()

	if(file MATCHES "artvg_ge_")
		target_link_libraries(${file} mpp_ge ${LIBDRM} m pthread)
	else()
		target_link_libraries(${file} artvg ${LIBDRM} m pthread)
	endif()
	target_link_libraries(${file} mpp_disp mpp_decoder mpp_base)
	target_include_directories(${file} PUBLIC "${VAR}/drm/")
	set_target_properties(${file} PROPERTIES INSTALL_RPATH "/usr/local/lib")
endforeach(sourcefile ${APP_SOURCES_ALL})

if(DEFINED CMAKE_INSTALL_FULL_LIBDIR)
	foreach(binfile ${bin})
		install(TARGETS ${binfile}
			RUNTIME DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}")
	endforeach(binfile ${bin})
endif() # CMAKE_INSTALL_FULL_LIBDIR
