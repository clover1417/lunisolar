cmake_minimum_required(VERSION 3.20)
project(LunarGUI VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
include(GNUInstallDirs)
include(../paths.cmake)
find_package(Qt6 6.4 REQUIRED COMPONENTS Quick QuickControls2 Concurrent Network Widgets ShaderTools)
add_executable(lunar-gui main.cpp ../capture/preferences.cpp ../capture/kit.cpp ../capture/icons.qrc studio.cpp studio.h ink.cpp ink.h board.cpp board.h stroke.cpp stroke.h words.cpp words.h colors.h document.cpp document.h grade.cpp grade.h ui.qrc)
qt_add_qml_module(lunar-gui
    URI Lunar
    VERSION 1.0
    RESOURCE_PREFIX /
    NO_RESOURCE_TARGET_PATH
    NO_IMPORT_SCAN
    # Embed QML source. Native qmlcachegen output can bind to private Qt symbols.
    NO_CACHEGEN
    QML_FILES
        Boot.qml Main.qml LunarWindow.qml Fade.qml MediaShade.qml Album.qml Crop.qml Sheet.qml Field.qml DialogHub.qml ExportDialog.qml LabelText.qml
        Bar.qml Rail.qml BrushBar.qml PlaybackControls.qml Sidebar.qml PixelActions.qml
        ActionMenu.qml PlaybackOptions.qml ChoicePopup.qml Icon.qml Glyphs.js Tool.qml MediaPane.qml
        Quiet.qml Editor.qml Inspector.qml TextPicker.qml ColorMenu.qml Photo.qml Thickness.qml
)
qt_add_shaders(lunar-gui shaders PREFIX "/" FILES photo.frag)
target_link_libraries(lunar-gui PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::Concurrent Qt6::Network Qt6::Widgets)
target_compile_options(lunar-gui PRIVATE -Wall -Wextra -Wpedantic)
install(TARGETS lunar-gui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
option(PLAYBACK "Build Lunar libmpv player" ON)
if(PLAYBACK)
    find_package(Qt6 6.4 REQUIRED COMPONENTS OpenGL)
    # Some mpv.pc files require private codec SDKs even for a shared-library consumer.
    find_path(MPV_INCLUDE_DIR NAMES mpv/client.h REQUIRED)
    find_library(MPV_LIBRARY NAMES mpv REQUIRED)
    add_library(mpv::client INTERFACE IMPORTED)
    target_include_directories(mpv::client INTERFACE "${MPV_INCLUDE_DIR}")
    target_link_libraries(mpv::client INTERFACE "${MPV_LIBRARY}")
    add_library(lunar-video MODULE video.cpp)
    target_link_libraries(lunar-video PRIVATE Qt6::Quick Qt6::OpenGL mpv::client)
    target_link_options(lunar-video PRIVATE "LINKER:--no-undefined")
    target_compile_options(lunar-video PRIVATE -Wall -Wextra -Wpedantic)
    install(TARGETS lunar-video LIBRARY DESTINATION lib/lunar)
endif()
include(CTest)
if(BUILD_TESTING)
    add_executable(lunar-doc-test doctest.cpp board.cpp stroke.cpp document.cpp document.h grade.cpp grade.h)
    target_link_libraries(lunar-doc-test PRIVATE Qt6::Gui)
    add_test(NAME documents COMMAND lunar-doc-test)
    add_executable(lunar-word-test wordtest.cpp words.cpp words.h colors.h)
    target_link_libraries(lunar-word-test PRIVATE Qt6::Gui Qt6::Concurrent)
    add_test(NAME words COMMAND lunar-word-test)
    set_tests_properties(documents words PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null;QT_IM_MODULE=compose;QT_FORCE_STDERR_LOGGING=1;QT_QPA_PLATFORMTHEME=basic")
endif()
