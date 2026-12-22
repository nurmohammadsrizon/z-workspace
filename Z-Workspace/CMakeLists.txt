cmake_minimum_required(VERSION 3.16)
project(ZCode VERSION 2.079 DESCRIPTION "Z Code desktop development environment" HOMEPAGE_URL "https://github.com/nurmohammadsrizon/z-workspace" LANGUAGES CXX)

option(ZCODE_DEVELOPMENT_BUILD "Build with development labeling and diagnostics" OFF)
option(ZCODE_WITH_WEBENGINE "Use Qt WebEngine (Chromium) for the Web Link panel when it is installed" ON)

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

# Windows VERSIONINFO fields are numeric, so strip leading zeros and supply
# missing version components before configuring the resource file.
foreach(component MAJOR MINOR PATCH)
    set(version_part "${PROJECT_VERSION_${component}}")
    string(REGEX REPLACE "^0+" "" version_part "${version_part}")
    if("${version_part}" STREQUAL "")
        set(version_part "0")
    endif()
    set(ZCODE_RC_VERSION_${component} "${version_part}")
endforeach()

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network Concurrent)
if(QT_VERSION_MAJOR EQUAL 6)
    find_package(Qt6 REQUIRED COMPONENTS OpenGLWidgets)
endif()

# Qt WebEngine gives Web Link a real browser engine (HTML, CSS, JavaScript, media).
# It is optional: without it the panel falls back to a basic HTML viewer.
set(ZCODE_HAS_WEBENGINE OFF)
if(QT_VERSION_MAJOR EQUAL 6 AND ZCODE_WITH_WEBENGINE)
    find_package(Qt6 QUIET OPTIONAL_COMPONENTS WebEngineWidgets)
    if(TARGET Qt6::WebEngineWidgets)
        set(ZCODE_HAS_WEBENGINE ON)
    endif()
endif()
if(ZCODE_HAS_WEBENGINE)
    message(STATUS "Qt WebEngine found: Web Link uses the Chromium engine")
else()
    message(STATUS "Qt WebEngine not found: Web Link uses the basic HTML viewer")
endif()

add_executable(zcode
    resources.qrc
    main.cpp
    Theme.h
    Fx.h Fx.cpp
    Polish.h Polish.cpp
    Widgets.h Widgets.cpp
    Monitors.h Monitors.cpp
    OperationsPanel.h OperationsPanel.cpp
    BrowserPanel.h BrowserPanel.cpp
    ApiTesterPanel.h ApiTesterPanel.cpp
    FileReaderDialog.h FileReaderDialog.cpp
    CodeEditor.h CodeEditor.cpp
    CodeIntel.h CodeIntel.cpp
    WorkspaceEditor.h WorkspaceEditor.cpp
    RunSupport.h RunSupport.cpp
    TerminalWidget.h TerminalWidget.cpp
    MainWindow.h MainWindow.cpp
)

target_link_libraries(zcode PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Network
    Qt${QT_VERSION_MAJOR}::Concurrent
)
if(ZCODE_HAS_WEBENGINE)
    target_compile_definitions(zcode PRIVATE ZCODE_WEBENGINE=1)
    target_link_libraries(zcode PRIVATE Qt6::WebEngineWidgets)
endif()
if(ZCODE_DEVELOPMENT_BUILD)
    target_compile_definitions(zcode PRIVATE ZCODE_DEVELOPMENT_BUILD=1)
endif()
if(QT_VERSION_MAJOR EQUAL 6)
    target_link_libraries(zcode PRIVATE Qt6::OpenGLWidgets)
endif()

if(WIN32)
    # Start as a GUI application instead of opening a console window alongside it.
    set_target_properties(zcode PROPERTIES WIN32_EXECUTABLE TRUE)
    target_link_libraries(zcode PRIVATE iphlpapi)
    configure_file(app_icon.rc.in ${CMAKE_CURRENT_BINARY_DIR}/app_icon.rc @ONLY)
    target_sources(zcode PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/app_icon.rc)
elseif(UNIX)
    target_link_libraries(zcode PRIVATE util)
endif()

install(TARGETS zcode
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
if(UNIX AND NOT APPLE)
    install(FILES zcode.desktop DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications)
    install(FILES assets/zcode.svg DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/scalable/apps RENAME zcode.svg)
    install(FILES assets/zcode.png DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/512x512/apps RENAME zcode.png)
endif()
install(FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/LICENSE.txt
    ${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.txt
    DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/z-code
)
if(UNIX AND NOT APPLE)
    install(FILES debian/copyright DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/z-code RENAME copyright)
endif()

# Include Qt's platform plugins and runtime libraries in install trees and CPack packages.
# Qt's deployment CMake API is available with Qt 6.3 and newer.
if(QT_VERSION_MAJOR EQUAL 6 AND COMMAND qt_generate_deploy_app_script)
    if(WIN32)
        # Keep the MSVC runtime beside the executable so a clean Windows
        # machine can start Z Code without a separately installed redist.
        qt_generate_deploy_app_script(
            TARGET zcode
            OUTPUT_SCRIPT zcode_deploy_script
        )
    elseif(Qt6Core_VERSION VERSION_LESS 6.5)
        qt_generate_deploy_app_script(
            TARGET zcode
            FILENAME_VARIABLE zcode_deploy_script
            NO_UNSUPPORTED_PLATFORM_ERROR
        )
    else()
        qt_generate_deploy_app_script(
            TARGET zcode
            OUTPUT_SCRIPT zcode_deploy_script
            NO_UNSUPPORTED_PLATFORM_ERROR
        )
    endif()
    install(SCRIPT ${zcode_deploy_script})
endif()

if(CMAKE_BUILD_TYPE STREQUAL "" OR NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(WIN32)
    set(CPACK_GENERATOR "NSIS")
    set(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")
    set(CPACK_NSIS_DISPLAY_NAME "Z Code")
    set(CPACK_NSIS_PACKAGE_NAME "Z Code")
    set(CPACK_NSIS_MUI_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/zcode.ico")
    set(CPACK_NSIS_MUI_UNIICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/zcode.ico")
    set(CPACK_NSIS_INSTALLED_ICON_NAME "bin/zcode.exe")
    set(CPACK_NSIS_MENU_LINKS "bin/zcode.exe" "Z Code")
    set(CPACK_NSIS_MUI_FINISHPAGE_RUN "bin/zcode.exe")
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
    set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS
        "CreateShortCut \\\"$DESKTOP\\\\Z Code.lnk\\\" \\\"$INSTDIR\\\\bin\\\\zcode.exe\\\" \\\"\\\" \\\"$INSTDIR\\\\bin\\\\zcode.exe\\\" 0")
    set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS "Delete \\\"$DESKTOP\\\\Z Code.lnk\\\"")
    set(CPACK_PACKAGE_FILE_NAME "z-code-${PROJECT_VERSION}-win64")
elseif(UNIX AND NOT APPLE)
    set(CPACK_GENERATOR "DEB;TGZ")
endif()
set(CPACK_PACKAGE_DIRECTORY "${CMAKE_SOURCE_DIR}/dist")
set(CPACK_PACKAGE_NAME "z-code")
set(CPACK_PACKAGE_VENDOR "Nur Mohammad Srizon")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Z Code desktop application")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/nurmohammadsrizon/z-workspace")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE.txt")
if(UNIX AND NOT APPLE)
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Nur Mohammad Srizon")
    set(CPACK_DEBIAN_PACKAGE_SECTION "devel")
    set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
    set(CPACK_DEBIAN_FILE_NAME "DEB-DEFAULT")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
endif()
include(CPack)
