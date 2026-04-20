cmake_minimum_required(VERSION 3.19)
project(PreservIcon LANGUAGES CXX)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Widgets Concurrent Svg)

qt_standard_project_setup()

qt_add_executable(PreservIcon
    main.cpp
    mainwindow.cpp
    mainwindow.h
    mainwindow.ui
    app.rc

    DesktopIcons.cpp
    LayoutManager.cpp
    DesktopIcons.h LayoutManager.h
)

qt_add_resources(PreservIcon "app_resources"
    PREFIX "/app"
    FILES
        icon.ico
)

target_link_libraries(PreservIcon
    PRIVATE
        Qt::Core
        Qt::Widgets
        Qt::Concurrent
        Qt::Svg
        comctl32
)

install(TARGETS PreservIcon
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

qt_generate_deploy_app_script(
    TARGET PreservIcon
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT ${deploy_script})
