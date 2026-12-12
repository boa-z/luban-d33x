cmake_minimum_required(VERSION 3.1 FATAL_ERROR)

project(aic-qt5-demo LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets)

link_directories(/usr/local/lib)

add_executable(aic-qt5-demo
    main.cpp
    app/mainwindow.cpp
    app/navigationrail.cpp
    app/statusbar.cpp
    pages/pagebase.cpp
    pages/homepage.cpp
    pages/artvgpage.cpp
    pages/videopage.cpp
    pages/gallerypage.cpp
    pages/systempage.cpp
    pages/settingspage.cpp
    pages/touchpage.cpp
    pages/wifipage.cpp
    touch/testview.cpp
    touch/singlepointerview.cpp
    touch/multipointerview.cpp
    touch/slideview.cpp
    touch/zoomview.cpp
    touch/cubeview.cpp
    touch/cuberenderer.cpp
    widgets/pathicon.cpp
    widgets/glasscard.cpp
    widgets/glasspanel.cpp
    widgets/statpill.cpp
    widgets/toggleswitch.cpp
    theme/thememanager.cpp
    services/sysinfoservice.cpp
    services/videoservice.cpp
    services/wifiservice.cpp
)

target_include_directories(aic-qt5-demo PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    /usr/local/include
)

target_link_libraries(aic-qt5-demo
    Qt5::Core
    Qt5::Gui
    Qt5::Widgets
    media_player
    wifi_http_config
    wpa_client
    pthread
)

# Standalone network-stream player: the UI kills this process to stop
# playback, so tearing down a stalled stream never blocks the Qt loop.
add_executable(aic_stream_player tools/aic_stream_player.c)
target_include_directories(aic_stream_player PRIVATE /usr/local/include)
target_link_libraries(aic_stream_player media_player)
install(TARGETS aic_stream_player RUNTIME DESTINATION /usr/local/aic-qt5-demo)

install(TARGETS aic-qt5-demo RUNTIME DESTINATION /usr/local/aic-qt5-demo)

install(DIRECTORY fonts/
        DESTINATION /usr/local/aic-qt5-demo/fonts
        FILES_MATCHING PATTERN "*.ttf")

install(DIRECTORY media/
        DESTINATION /usr/local/aic-qt5-demo/media
        FILES_MATCHING PATTERN "*.jpg" PATTERN "*.jpeg"
                       PATTERN "*.png" PATTERN "*.mp4" PATTERN "*.mp3"
                       PATTERN "*.spectrum")
