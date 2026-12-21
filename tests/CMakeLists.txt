set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_target_property(app_libraries QtScrcpy LINK_LIBRARIES)
if("Qt6::Widgets" IN_LIST app_libraries)
    set(QT_VERSION_MAJOR 6)
else()
    set(QT_VERSION_MAJOR 5)
endif()
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Test)

add_executable(qtscrcpy_fake_adb fakeadb.cpp)
target_link_libraries(qtscrcpy_fake_adb PRIVATE Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Gui)

add_executable(device_management_test
    devicemanagementpaneltest.cpp
    ../QtScrcpy/ui/devicemanagementpanel.h
    ../QtScrcpy/ui/devicemanagementpanel.cpp
    ../QtScrcpy/res/devicehelper.qrc
    ../QtScrcpy/QtScrcpyCore/include/adbprocess.h
    ../QtScrcpy/QtScrcpyCore/src/adb/adbprocess.cpp
    ../QtScrcpy/QtScrcpyCore/src/adb/adbprocessimpl.h
    ../QtScrcpy/QtScrcpyCore/src/adb/adbprocessimpl.cpp
)
target_include_directories(device_management_test PRIVATE
    ../QtScrcpy/ui
    ../QtScrcpy/QtScrcpyCore/include
    ../QtScrcpy/QtScrcpyCore/src/adb
)
target_link_libraries(device_management_test PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Test)
if(MSVC)
    # Compile the panel and its Unicode literals with the same encoding as the app.
    target_compile_options(device_management_test PRIVATE /utf-8)
endif()
target_compile_definitions(device_management_test PRIVATE FAKE_ADB_PATH="$<TARGET_FILE:qtscrcpy_fake_adb>")
add_dependencies(device_management_test qtscrcpy_fake_adb)
add_test(NAME device_management COMMAND device_management_test -o -,txt -o "${CMAKE_CURRENT_BINARY_DIR}/device_management.txt,txt")
set_tests_properties(device_management PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
if(WIN32)
    # Qt 5's Windows QMessageBox accesses native window handles in showEvent;
    # the offscreen plugin cannot provide them. Use the runner's native backend.
    set_tests_properties(device_management PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
endif()

add_executable(file_handler_test
    filehandlertest.cpp
    ../QtScrcpy/QtScrcpyCore/src/device/filehandler/apkmanifest.cpp
    ../QtScrcpy/QtScrcpyCore/src/device/filehandler/filehandler.h
    ../QtScrcpy/QtScrcpyCore/src/device/filehandler/filehandler.cpp
    ../QtScrcpy/QtScrcpyCore/include/adbprocess.h
    ../QtScrcpy/QtScrcpyCore/src/adb/adbprocess.cpp
    ../QtScrcpy/QtScrcpyCore/src/adb/adbprocessimpl.h
    ../QtScrcpy/QtScrcpyCore/src/adb/adbprocessimpl.cpp
)
target_include_directories(file_handler_test PRIVATE
    ../QtScrcpy/QtScrcpyCore/src/device/filehandler
    ../QtScrcpy/QtScrcpyCore/include
    ../QtScrcpy/QtScrcpyCore/src/adb
)
target_link_libraries(file_handler_test PRIVATE Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Test)
target_compile_definitions(file_handler_test PRIVATE FAKE_ADB_PATH="$<TARGET_FILE:qtscrcpy_fake_adb>")
target_compile_definitions(file_handler_test PRIVATE TEST_APK_PATH="${CMAKE_SOURCE_DIR}/QtScrcpy/sndcpy/sndcpy.apk")
add_dependencies(file_handler_test qtscrcpy_fake_adb)
add_test(NAME file_handler COMMAND file_handler_test -o -,txt -o "${CMAKE_CURRENT_BINARY_DIR}/file_handler.txt,txt")
set_tests_properties(file_handler PROPERTIES TIMEOUT 30)
if(WIN32)
    # Archive cases start native PowerShell processes, which are slower than unzip.
    set_tests_properties(file_handler PROPERTIES TIMEOUT 180)
endif()

find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Network)
add_executable(stream_disconnect_test streamdisconnecttest.cpp)
target_include_directories(stream_disconnect_test PRIVATE
    ../QtScrcpy/QtScrcpyCore/src/device
    ../QtScrcpy/QtScrcpyCore/src/device/demuxer
    ../QtScrcpy/QtScrcpyCore/src/device/server
    ../QtScrcpy/QtScrcpyCore/src/device/decoder
    ../QtScrcpy/QtScrcpyCore/src/third_party/ffmpeg/include
)
target_link_libraries(stream_disconnect_test PRIVATE QtScrcpyCore Qt${QT_VERSION_MAJOR}::Gui Qt${QT_VERSION_MAJOR}::Test Qt${QT_VERSION_MAJOR}::Network)
add_test(NAME stream_disconnect COMMAND stream_disconnect_test -o -,txt -o "${CMAKE_CURRENT_BINARY_DIR}/stream_disconnect.txt,txt")
set_tests_properties(stream_disconnect PROPERTIES TIMEOUT 15)

# Exercise the actual main-window selection and panel lifecycle on the desktop target.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Threads REQUIRED)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Network Multimedia)
    if(QT_VERSION_MAJOR EQUAL 5)
        find_package(Qt5 REQUIRED COMPONENTS X11Extras)
    else()
        find_package(Qt6 REQUIRED COMPONENTS OpenGL OpenGLWidgets)
    endif()
    set(CMAKE_AUTOUIC ON)
    set(CMAKE_AUTORCC ON)
    get_target_property(app_sources QtScrcpy SOURCES)
    set(dialog_sources)
    foreach(source IN LISTS app_sources)
        if(NOT source STREQUAL "main.cpp")
            list(APPEND dialog_sources "${CMAKE_SOURCE_DIR}/QtScrcpy/${source}")
        endif()
    endforeach()
    add_executable(device_dialog_test dialogtest.cpp ${dialog_sources})
    get_target_property(app_includes QtScrcpy INCLUDE_DIRECTORIES)
    target_include_directories(device_dialog_test PRIVATE ${app_includes} "${CMAKE_SOURCE_DIR}/QtScrcpy")
    target_link_libraries(device_dialog_test PRIVATE ${app_libraries} Qt${QT_VERSION_MAJOR}::Test)
    target_compile_definitions(device_dialog_test PRIVATE FAKE_ADB_PATH="$<TARGET_FILE:qtscrcpy_fake_adb>")
    add_dependencies(device_dialog_test qtscrcpy_fake_adb)
    add_test(NAME device_dialog COMMAND device_dialog_test)
    set_tests_properties(device_dialog PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
endif()
