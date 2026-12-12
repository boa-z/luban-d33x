cmake_minimum_required(VERSION 3.1 FATAL_ERROR)

project(test-qt5-plugins LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets)

add_executable(test_qt5_plugins
    main.cpp
    imagecache.cpp
    cubelabel.cpp
    cubepage.cpp
    compositingpage.cpp
    testlabels.cpp
    testspage.cpp
)

target_link_libraries(test_qt5_plugins
    Qt5::Core
    Qt5::Gui
    Qt5::Widgets
)

install(TARGETS test_qt5_plugins RUNTIME DESTINATION bin)

# Install test images for MPP hardware decode testing
install(DIRECTORY images/
        DESTINATION share/test-qt5-plugins/images
        FILES_MATCHING PATTERN "*.jpg" PATTERN "*.jpeg" PATTERN "*.png")

# Install bundled test fonts: the rootfs has no system fonts, the app
# loads these at startup via QFontDatabase::addApplicationFont()
install(DIRECTORY fonts/
        DESTINATION share/test-qt5-plugins/fonts
        FILES_MATCHING PATTERN "*.ttf")
