cmake_minimum_required(VERSION 3.0 FATAL_ERROR)
project(test_sai_loopback LANGUAGES C)

set(CMAKE_C_STANDARD 99)

find_library(ALSA_LIBRARY asound REQUIRED)
find_library(PTHREAD_LIBRARY pthread REQUIRED)

add_compile_options(-Wall -Werror)

add_executable(test_sai_loopback test-sai-loopback.c)

target_link_libraries(test_sai_loopback
	${ALSA_LIBRARY}
	${PTHREAD_LIBRARY}
	m
)

include(GNUInstallDirs)
install(TARGETS test_sai_loopback
	RUNTIME DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}"
)
