
add_library(artvg SHARED
    artvg.c
    artvg_matrix.c
    artvg_image.c
    artvg_path.c
    drv/linux_drv.c
    os/linux_os.c
)

set_target_properties(artvg PROPERTIES FOLDER "artvg")

target_include_directories(artvg PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(artvg mpp_base m)

add_library(mpp_ge SHARED
    artvg_ge_adapter.c
)

set_target_properties(mpp_ge PROPERTIES FOLDER "artvg")

target_include_directories(mpp_ge PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(mpp_ge artvg)

if(DEFINED CMAKE_INSTALL_FULL_LIBDIR)
    install(TARGETS artvg LIBRARY DESTINATION "${CMAKE_INSTALL_FULL_LIBDIR}")
    install(TARGETS mpp_ge LIBRARY DESTINATION "${CMAKE_INSTALL_FULL_LIBDIR}")
endif() # CMAKE_INSTALL_FULL_LIBDIR
