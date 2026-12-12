cmake_minimum_required(VERSION 3.0 FATAL_ERROR)

project(wifi_http_config LANGUAGES C)

# Suppress cmake unused warning
set(ignore ${BUILD_DOC} ${BUILD_DOCS} ${BUILD_EXAMPLE} ${BUILD_EXAMPLES}
    ${BUILD_SHARED_LIBS}${BUILD_TEST}${BUILD_TESTING}${BUILD_TESTS})

add_library(wifi_http_config STATIC wifi_http_config.c)

target_include_directories(wifi_http_config PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(wifi_http_config PUBLIC wpa_client pthread)

if(NOT CMAKE_INSTALL_PREFIX)
    message(FATAL_ERROR "ERROR: CMAKE_INSTALL_PREFIX is not defined.")
endif()
include(GNUInstallDirs)

install(TARGETS wifi_http_config ARCHIVE DESTINATION ${CMAKE_INSTALL_FULL_LIBDIR})
install(FILES wifi_http_config.h DESTINATION ${CMAKE_INSTALL_FULL_INCLUDEDIR})

# Portal resources: AP template, DHCP pool and the pages served to the phone.
install(FILES files/hostapd.conf files/udhcpd.conf files/wpa_supplicant.conf
        DESTINATION ${TARGET_DIR}/etc/wifi)
install(DIRECTORY html DESTINATION ${TARGET_DIR}/etc/wifi)
