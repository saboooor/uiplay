cmake_minimum_required(VERSION 3.21)

project(UiPlayQt VERSION 1.0.0 LANGUAGES CXX)

set(UIPLAY_VERSION "1.0.0-alpha")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Concurrent Gui ShaderTools Widgets Quick Qml QuickControls2 Network DBus)
qt_standard_project_setup(REQUIRES 6.5 SUPPORTS_UP_TO 6.8)

add_library(uiplay-backend STATIC
    src/appcontroller.cpp
    src/appcontroller.h
    src/metadatareader.cpp
    src/metadatareader.h
    src/mprisservice.cpp
    src/mprisservice.h
    src/discordrpc.cpp
    src/discordrpc.h
    src/audioanalyzer.cpp
    src/audioanalyzer.h
)

target_include_directories(uiplay-backend PUBLIC src)
target_link_libraries(uiplay-backend PUBLIC
    Qt6::Core Qt6::Concurrent Qt6::Gui Qt6::Widgets Qt6::Network Qt6::DBus
)

qt_add_executable(uiplay-qt src/main.cpp)

qt_add_qml_module(uiplay-qt
    URI UiPlay
    VERSION 1.0
    QML_FILES qml/Main.qml
)

qt_add_resources(uiplay-qt uiplay-control-icons
    PREFIX "/icons"
    BASE icons
    FILES
        icons/edit-delete.png
        icons/go-down.png
        icons/go-up.png
        icons/media-playback-pause.png
        icons/media-playback-start.png
        icons/media-skip-backward.png
        icons/media-skip-forward.png
        icons/settings-configure.png
        icons/utilities-terminal.png
)

qt_add_shaders(uiplay-qt uiplay-background-shaders
    PREFIX "/shaders"
    BASE shaders
    FILES
        shaders/blended_background.frag
        shaders/rounded_cover.frag
)

target_link_libraries(uiplay-qt PRIVATE
    uiplay-backend Qt6::ShaderTools Qt6::Quick Qt6::Qml Qt6::QuickControls2
)
target_compile_definitions(uiplay-qt PRIVATE UIPLAY_VERSION="${UIPLAY_VERSION}")

if(BUILD_TESTING)
    enable_testing()
    find_package(Qt6 6.5 REQUIRED COMPONENTS Test)
    foreach(component audioanalyzer metadatareader appcontroller)
        qt_add_executable(tst_${component} tests/tst_${component}.cpp)
        target_link_libraries(tst_${component} PRIVATE uiplay-backend Qt6::Test)
        add_test(NAME ${component} COMMAND tst_${component})
        set_tests_properties(${component} PROPERTIES TIMEOUT 15 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endforeach()

    # The unversioned qmltestrunner on PATH can belong to Qt 5.
    if(TARGET Qt6::qmltestrunner)
        add_test(NAME layout COMMAND Qt6::qmltestrunner
            -input "${CMAKE_CURRENT_SOURCE_DIR}/tests")
        set_tests_properties(layout PROPERTIES TIMEOUT 15
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
    endif()

    find_program(DESKTOP_FILE_VALIDATE desktop-file-validate)
    if(DESKTOP_FILE_VALIDATE)
        add_test(NAME desktop-entry COMMAND "${DESKTOP_FILE_VALIDATE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/packaging/ca.saboor.uiplay.desktop")
    endif()
    find_program(APPSTREAMCLI appstreamcli)
    if(APPSTREAMCLI)
        add_test(NAME appstream COMMAND "${APPSTREAMCLI}" validate --no-net
            "${CMAKE_CURRENT_SOURCE_DIR}/packaging/ca.saboor.uiplay.xml")
    endif()

    # The scripts create a private session bus and launch fake receivers.
    find_program(BASH_EXECUTABLE bash)
    find_program(DBUS_RUN_SESSION dbus-run-session)
    find_program(BUSCTL_EXECUTABLE busctl)
    find_program(STDBUF_EXECUTABLE stdbuf)
    if(BASH_EXECUTABLE AND DBUS_RUN_SESSION AND BUSCTL_EXECUTABLE AND STDBUF_EXECUTABLE)
        foreach(scenario playback-control playback-progress playback-session receiver-exit)
            add_test(NAME ${scenario}
                COMMAND "${BASH_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/${scenario}.sh" $<TARGET_FILE:uiplay-qt>)
            set_tests_properties(${scenario} PROPERTIES TIMEOUT 30)
        endforeach()
    endif()
endif()

install(TARGETS uiplay-qt
    BUNDLE DESTINATION .
    RUNTIME DESTINATION bin
)
install(FILES packaging/ca.saboor.uiplay.desktop
    DESTINATION share/applications
)
install(FILES packaging/ca.saboor.uiplay.xml
    DESTINATION share/metainfo
    RENAME ca.saboor.uiplay.metainfo.xml
)
install(FILES packaging/ca.saboor.uiplay.png
    DESTINATION share/icons/hicolor/512x512/apps
)

set(CPACK_PACKAGE_NAME "uiplay-qt")
set(CPACK_PACKAGE_VENDOR "LuminescentDev")
set(CPACK_PACKAGE_CONTACT "LuminescentDev")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Native AirPlay receiver with MPRIS and Discord Rich Presence")
set(CPACK_PACKAGE_VERSION "${UIPLAY_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "uiplay-qt-${UIPLAY_VERSION}-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_GENERATOR "DEB")
set(CPACK_DEBIAN_PACKAGE_NAME "uiplay-qt")
set(CPACK_DEBIAN_PACKAGE_VERSION "1.0.0~alpha")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION "sound")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "shairport-sync, avahi-utils, pulseaudio-utils")
include(CPack)
