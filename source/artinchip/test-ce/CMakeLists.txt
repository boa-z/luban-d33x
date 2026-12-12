cmake_minimum_required(VERSION 3.0 FATAL_ERROR)

project(test-ce LANGUAGES C)

# Suppress cmake unused warning
set(ignore ${BUILD_DOC}	${BUILD_DOCS} ${BUILD_EXAMPLE} ${BUILD_EXAMPLES}
	${BUILD_SHARED_LIBS}${BUILD_TEST}${BUILD_TESTING}${BUILD_TESTS})

add_compile_options(-Wall -Werror)

aux_source_directory(kcapi SRC_KCAPI)
add_executable(crypto_kcapi ${SRC_KCAPI})

# Find libkcapi for link
find_library(LIBKCAPI_PATH libkcapi.so)
target_link_libraries(crypto_kcapi ${LIBKCAPI_PATH})

# Install
# install directories
if(NOT CMAKE_INSTALL_PREFIX)
	message(FATAL_ERROR "ERROR: CMAKE_INSTALL_PREFIX is not defined.")
endif()
include(GNUInstallDirs)

if(DEFINED CMAKE_INSTALL_FULL_BINDIR)
	install(TARGETS crypto_kcapi RUNTIME DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}")
	file(GLOB SCRIPT_LIST "test/*.sh")
	file(GLOB DER_LIST "test/data/*.der")
	message(${SCRIPT_LIST})
	message(${DER_LIST})
	# Create directory first
	install(DIRECTORY DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}/test")
	install(DIRECTORY DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}/test/data")
	# Install test scripts and data
	install(PROGRAMS ${SCRIPT_LIST} DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}/test")
	install(FILES ${DER_LIST} DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}/test/data")
endif() # CMAKE_INSTALL_FULL_BINDIR
