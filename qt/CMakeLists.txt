cmake_minimum_required(VERSION 3.21)

project(UiPlayQt VERSION 1.0.0 LANGUAGES CXX)

set(UIPLAY_VERSION "1.0.0-alpha")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Concurrent Gui ShaderTools Widgets Quick Qml QuickControls2 Network DBus)
qt_standard_project_setup(REQUIRES 6.5)

qt_add_executable(uiplay-qt
    src/main.cpp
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

qt_add_qml_module(uiplay-qt
    URI UiPlay
    VERSION 1.0
    QML_FILES qml/Main.qml
)

qt_add_shaders(uiplay-qt uiplay-background-shaders
    PREFIX "/shaders"
    BASE shaders
    FILES
        shaders/blended_background.frag
        shaders/rounded_cover.frag
)

target_link_libraries(uiplay-qt PRIVATE
    Qt6::Core Qt6::Concurrent Qt6::Gui Qt6::ShaderTools Qt6::Widgets Qt6::Quick Qt6::Qml Qt6::QuickControls2 Qt6::Network Qt6::DBus
)
target_compile_definitions(uiplay-qt PRIVATE UIPLAY_VERSION="${UIPLAY_VERSION}")

if(BUILD_TESTING)
    enable_testing()
    find_package(Qt6 6.5 REQUIRED COMPONENTS Test)

    qt_add_executable(tst_audioanalyzer tests/tst_audioanalyzer.cpp src/audioanalyzer.cpp)
    target_include_directories(tst_audioanalyzer PRIVATE src)
    target_link_libraries(tst_audioanalyzer PRIVATE Qt6::Test Qt6::Concurrent)
    add_test(NAME audioanalyzer COMMAND tst_audioanalyzer)
    set_tests_properties(audioanalyzer PROPERTIES TIMEOUT 15)

    qt_add_executable(tst_metadatareader tests/tst_metadatareader.cpp src/metadatareader.cpp)
    target_include_directories(tst_metadatareader PRIVATE src)
    target_link_libraries(tst_metadatareader PRIVATE Qt6::Test)
    add_test(NAME metadatareader COMMAND tst_metadatareader)
    set_tests_properties(metadatareader PROPERTIES TIMEOUT 15)

    if(TARGET Qt6::qmltestrunner AND NOT CMAKE_CROSSCOMPILING)
        add_test(NAME player-layout COMMAND Qt6::qmltestrunner -input "${CMAKE_CURRENT_SOURCE_DIR}/tests")
        set_tests_properties(player-layout PROPERTIES TIMEOUT 45
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING)
        find_program(BASH_EXECUTABLE bash)
        find_program(DBUS_RUN_SESSION dbus-run-session)
        find_program(BUSCTL_EXECUTABLE busctl)
        find_program(STDBUF_EXECUTABLE stdbuf)
        if(BASH_EXECUTABLE AND DBUS_RUN_SESSION AND BUSCTL_EXECUTABLE AND STDBUF_EXECUTABLE)
            foreach(test IN ITEMS playback-control playback-progress receiver-exit)
                add_test(NAME ${test} COMMAND "${BASH_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/${test}.sh" "$<TARGET_FILE:uiplay-qt>")
                set_tests_properties(${test} PROPERTIES TIMEOUT 45
                    ENVIRONMENT "QT_QUICK_CONTROLS_STYLE=Basic;QT_QPA_PLATFORMTHEME=")
            endforeach()
        else()
            message(STATUS "Skipping receiver tests (need bash, dbus-run-session, busctl and stdbuf)")
        endif()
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
