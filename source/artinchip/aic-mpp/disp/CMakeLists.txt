
add_library(mpp_disp SHARED
    mpp_disp_device.c
    mpp_disp_commit.c
    mpp_disp_output.c
    mpp_disp_layer.c
    util/format.c
    util/buffer.c
    planner/mpp_disp_planner.c
    commit/mpp_disp_commit_direct.c
    commit/mpp_disp_commit_ipc.c
    commit/mpp_disp_async.c
    ipc/mpp_disp_transport.c
    ipc/server/mpp_disp_server_socket.c
    ipc/server/mpp_disp_server_batch.c
    ipc/server/mpp_disp_server.c
    ipc/server/mpp_disp_client_mgr.c
    ipc/client/mpp_disp_client.c
)

set_target_properties(mpp_disp PROPERTIES FOLDER "mpp_disp")

target_compile_options(mpp_disp PRIVATE
    -Wall
    -Werror
)

target_link_libraries(mpp_disp drm mpp_ge pthread rt)

if(DEFINED CMAKE_INSTALL_FULL_LIBDIR)
    install(TARGETS mpp_disp RUNTIME DESTINATION "${CMAKE_INSTALL_FULL_LIBDIR}")
endif() # CMAKE_INSTALL_FULL_LIBDIR

target_include_directories(mpp_disp PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/../include"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${DRM_INCLUDE_DIR}"
)


if(MPP_DISP_EXAMPLES)
	add_subdirectory(examples)
endif()

############################### mpp_disp_server ###############################
add_executable(mpp_disp_server
    ipc/server/mpp_disp_server_daemon.c
)

set_target_properties(mpp_disp_server PROPERTIES FOLDER "mpp_disp")

target_compile_options(mpp_disp_server PRIVATE
    -Wall
    -Werror
)

target_include_directories(mpp_disp_server PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../include"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/ipc/server"
    "${DRM_INCLUDE_DIR}"
)

target_link_libraries(mpp_disp_server mpp_disp drm pthread)

set_target_properties(mpp_disp_server PROPERTIES INSTALL_RPATH "/usr/local/lib")

if(DEFINED CMAKE_INSTALL_FULL_BINDIR)
    install(TARGETS mpp_disp_server RUNTIME DESTINATION "${CMAKE_INSTALL_FULL_BINDIR}")
endif() # CMAKE_INSTALL_FULL_BINDIR
