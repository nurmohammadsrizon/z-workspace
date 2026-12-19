cmake_minimum_required(VERSION 3.16)
project(ZWorkSpace VERSION 2.079 LANGUAGES CXX)

option(ZWORKSPACE_DEVELOPMENT_BUILD "Build with development labeling and diagnostics" OFF)

include(GNUInstallDirs)

if(WIN32 AND MSVC)
    # Keep the MSVC runtime beside the application so Windows installations do
    # not depend on a Visual C++ redistributable already being installed.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    include(InstallRequiredSystemLibraries)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network)
if(QT_VERSION_MAJOR EQUAL 6)
    find_package(Qt6 REQUIRED COMPONENTS OpenGLWidgets)
endif()

add_executable(zworkspace
    resources.qrc
    main.cpp
    Theme.h
    Fx.h Fx.cpp
    Widgets.h Widgets.cpp
    Monitors.h Monitors.cpp
    OperationsPanel.h OperationsPanel.cpp
    BrowserPanel.h BrowserPanel.cpp
    ApiTesterPanel.h ApiTesterPanel.cpp
    FileReaderDialog.h FileReaderDialog.cpp
    CodeEditor.h CodeEditor.cpp
    CodeIntel.h CodeIntel.cpp
    WorkspaceEditor.h WorkspaceEditor.cpp
    TerminalWidget.h TerminalWidget.cpp
    MainWindow.h MainWindow.cpp
)

target_link_libraries(zworkspace PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Network
)
if(ZWORKSPACE_DEVELOPMENT_BUILD)
    target_compile_definitions(zworkspace PRIVATE ZWORKSPACE_DEVELOPMENT_BUILD=1)
endif()
if(QT_VERSION_MAJOR EQUAL 6)
    target_link_libraries(zworkspace PRIVATE Qt6::OpenGLWidgets)
endif()

if(WIN32)
    # Start as a GUI application instead of opening a console window alongside it.
    set_target_properties(zworkspace PROPERTIES WIN32_EXECUTABLE TRUE)
    target_link_libraries(zworkspace PRIVATE iphlpapi)
    configure_file(app_icon.rc.in ${CMAKE_CURRENT_BINARY_DIR}/app_icon.rc @ONLY)
    target_sources(zworkspace PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/app_icon.rc)
elseif(UNIX)
    target_link_libraries(zworkspace PRIVATE util)
endif()

install(TARGETS zworkspace
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
if(UNIX AND NOT APPLE)
    install(FILES zworkspace.desktop DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications)
    install(FILES assets/zworkspace.svg DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/scalable/apps RENAME zworkspace.svg)
    install(FILES assets/zworkspace.png DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/512x512/apps RENAME zworkspace.png)
endif()

# Include Qt's platform plugins and runtime libraries in install trees and CPack packages.
# Qt's deployment CMake API is available with Qt 6.3 and newer.
if(QT_VERSION_MAJOR EQUAL 6 AND COMMAND qt_generate_deploy_app_script)
    if(Qt6Core_VERSION VERSION_LESS 6.5)
        qt_generate_deploy_app_script(
            TARGET zworkspace
            FILENAME_VARIABLE zworkspace_deploy_script
            NO_COMPILER_RUNTIME
            NO_UNSUPPORTED_PLATFORM_ERROR
        )
    else()
        qt_generate_deploy_app_script(
            TARGET zworkspace
            OUTPUT_SCRIPT zworkspace_deploy_script
            NO_COMPILER_RUNTIME
            NO_UNSUPPORTED_PLATFORM_ERROR
        )
    endif()
    install(SCRIPT ${zworkspace_deploy_script})
endif()

if(CMAKE_BUILD_TYPE STREQUAL "" OR NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(WIN32)
    set(CPACK_GENERATOR "NSIS")
    set(CPACK_NSIS_DISPLAY_NAME "Z Workspace")
    set(CPACK_NSIS_PACKAGE_NAME "Z Workspace")
    set(CPACK_NSIS_MUI_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/zworkspace.ico")
    set(CPACK_NSIS_MUI_UNIICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/zworkspace.ico")
    set(CPACK_NSIS_INSTALLED_ICON_NAME "bin/zworkspace.exe")
    set(CPACK_NSIS_MENU_LINKS "bin/zworkspace.exe" "Z Workspace")
    set(CPACK_NSIS_MUI_FINISHPAGE_RUN "zworkspace.exe")
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
elseif(UNIX AND NOT APPLE)
    set(CPACK_GENERATOR "DEB;TGZ")
endif()
set(CPACK_PACKAGE_DIRECTORY "${CMAKE_SOURCE_DIR}/dist")
set(CPACK_PACKAGE_NAME "z-workspace")
set(CPACK_PACKAGE_VENDOR "Z Workspace")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Z Workspace desktop application")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
if(UNIX AND NOT APPLE)
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Z Workspace Maintainers")
    set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
endif()
include(CPack)
