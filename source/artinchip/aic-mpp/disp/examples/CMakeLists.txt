# Standalone examples for the disp middleware.
#
# One .c file = one runnable scenario.  Every file is deliberately
# self-contained (public headers only, all helpers static) so that a
# customer can copy a single .c into another project.  Do not add a
# shared helper library or a shared header here: it would break that
# property.

file(GLOB EXAMPLE_SOURCES CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/mppd_example_*.c"
)

foreach(source ${EXAMPLE_SOURCES})
	get_filename_component(name ${source} NAME_WE)

	add_executable(${name} ${source})
	target_link_libraries(${name} mpp_disp mpp_base m)
	target_compile_options(${name} PRIVATE -Wall -Werror)
	set_target_properties(${name} PROPERTIES INSTALL_RPATH "/usr/local/lib")
	set_target_properties(${name} PROPERTIES FOLDER "mpp_disp/examples")

	if(DEFINED CMAKE_INSTALL_FULL_BINDIR)
		install(TARGETS ${name}
			RUNTIME DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}")
	endif()
endforeach()
