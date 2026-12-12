cmake_minimum_required(VERSION 3.0 FATAL_ERROR)

project(test-mtd-speed LANGUAGES C)

# Suppress cmake unused warning
set(ignore ${BUILD_DOC}	${BUILD_DOCS} ${BUILD_EXAMPLE} ${BUILD_EXAMPLES}
	${BUILD_SHARED_LIBS}${BUILD_TEST}${BUILD_TESTING}${BUILD_TESTS})

add_compile_options(-Wall -Werror)

option(BUILD_SPI_STRESS "Build spi stress test" OFF)

add_executable(nand_verify nand_verify_cmd.c nand_verify_core.c)

# Install
if(NOT CMAKE_INSTALL_PREFIX)
	message(FATAL_ERROR "ERROR: CMAKE_INSTALL_PREFIX is not defined.")
endif()
include(GNUInstallDirs)

if(DEFINED CMAKE_INSTALL_FULL_LIBDIR)
	install(TARGETS nand_verify RUNTIME DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}")
endif()

if(BUILD_SPI_STRESS)
	add_executable(spi_stress_test spi_stress_test.c)
	if(DEFINED CMAKE_INSTALL_FULL_LIBDIR)
		install(TARGETS spi_stress_test RUNTIME DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}")
	endif()
endif()

