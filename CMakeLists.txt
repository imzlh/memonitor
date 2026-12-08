cmake_minimum_required(VERSION 3.21)

project(memonitor VERSION 0.3.0 LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "MemMonitor requires Linux /proc and /sys interfaces.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Concurrent DBus Quick)
include(GNUInstallDirs)

add_library(memonitor_gui_backend MODULE src/gui_backend_module.cpp)
target_link_libraries(memonitor_gui_backend PRIVATE Qt6::Quick)
set_target_properties(memonitor_gui_backend PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)
file(RELATIVE_PATH MEMONITOR_GUI_BACKEND_RELATIVE_PATH
    "${CMAKE_INSTALL_FULL_BINDIR}"
    "${CMAKE_INSTALL_FULL_LIBDIR}/memonitor/${CMAKE_SHARED_MODULE_PREFIX}memonitor_gui_backend${CMAKE_SHARED_MODULE_SUFFIX}"
)

qt_add_executable(memonitor
    src/main.cpp
    src/gui_backend.cpp
    src/gui_backend.h
    src/snapshot_dump.cpp
    src/snapshot_dump.h
    src/memory_sampler.cpp
    src/memory_sampler.h
    src/monitor_policy.h
    src/main_window.cpp
    src/main_window.h
    src/dialog_button_box.h
    src/window_chrome.cpp
    src/window_chrome.h
    src/application_icon_resolver.cpp
    src/application_icon_resolver.h
    src/memory_pie_chart.cpp
    src/memory_pie_chart.h
    src/memory_history_chart.cpp
    src/memory_history_chart.h
    src/process_details_dialog.cpp
    src/process_details_dialog.h
    src/window_tracker.cpp
    src/window_tracker.h
    src/window_list_parser.cpp
    src/window_list_parser.h
)

target_compile_options(memonitor PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -Wconversion
    -Wsign-conversion
)

target_compile_definitions(memonitor PRIVATE MEMONITOR_VERSION="${PROJECT_VERSION}")
set_source_files_properties(src/gui_backend.cpp PROPERTIES
    COMPILE_DEFINITIONS "MEMONITOR_GUI_BACKEND_RELATIVE_PATH=\"${MEMONITOR_GUI_BACKEND_RELATIVE_PATH}\""
)
add_dependencies(memonitor memonitor_gui_backend)

target_link_libraries(memonitor PRIVATE
    Qt6::Widgets
    Qt6::Concurrent
    Qt6::DBus
)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_library(memonitor_gui_backend_fixture MODULE tests/gui_backend_fixture.cpp)
    target_link_libraries(memonitor_gui_backend_fixture PRIVATE Qt6::Core)
    set_target_properties(memonitor_gui_backend_fixture PROPERTIES
        OUTPUT_NAME memonitor_gui_backend
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/backend-tests"
    )
    qt_add_executable(memonitor_gui_backend_tests
        tests/gui_backend_test.cpp
        src/gui_backend.cpp
        src/gui_backend.h
    )
    target_include_directories(memonitor_gui_backend_tests PRIVATE src)
    target_link_libraries(memonitor_gui_backend_tests PRIVATE Qt6::Core Qt6::Test)
    target_compile_definitions(memonitor_gui_backend_tests PRIVATE
        MEMONITOR_BACKEND_TEST_RELATIVE_PATH="${MEMONITOR_GUI_BACKEND_RELATIVE_PATH}"
    )
    set_target_properties(memonitor_gui_backend_tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/backend-tests"
    )
    add_dependencies(memonitor_gui_backend_tests memonitor_gui_backend_fixture)
    add_test(NAME memonitor.gui_backend COMMAND memonitor_gui_backend_tests)
    set_tests_properties(memonitor.gui_backend PROPERTIES TIMEOUT 15)
    find_program(NODE_EXECUTABLE node)
    if(NODE_EXECUTABLE)
        add_test(NAME memonitor.window_script
            COMMAND ${NODE_EXECUTABLE} --max-old-space-size=64 ${CMAKE_CURRENT_SOURCE_DIR}/tests/window_script_test.mjs
        )
        set_tests_properties(memonitor.window_script PROPERTIES TIMEOUT 10)
    endif()

    qt_add_executable(memonitor_tests
        tests/memory_sampler_test.cpp
        src/snapshot_dump.cpp
        src/snapshot_dump.h
        src/memory_sampler.cpp
        src/memory_sampler.h
        src/monitor_policy.h
    )
    target_compile_options(memonitor_tests PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wsign-conversion
    )
    target_include_directories(memonitor_tests PRIVATE src)
    target_link_libraries(memonitor_tests PRIVATE Qt6::Test)
    add_dependencies(memonitor_tests memonitor)
    add_test(NAME memonitor.memory_sampler COMMAND memonitor_tests)
    add_test(NAME memonitor.cli_dump COMMAND memonitor --dump)
    set_tests_properties(memonitor.cli_dump PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=memonitor-invalid-platform"
        PASS_REGULAR_EXPRESSION "Memory disk /tmp:"
        TIMEOUT 30
    )

    qt_add_executable(memonitor_gui_tests
        tests/gui_smoke_test.cpp
        tests/gui_smoke_test.h
        tests/gui_test_support.h
        tests/gui_memory_test.cpp
        tests/gui_history_search_test.cpp
        tests/gui_details_actions_test.cpp
        tests/gui_zram_warnings_test.cpp
        tests/gui_process_refresh_test.cpp
        src/main_window.cpp
        src/main_window.h
        src/dialog_button_box.h
        src/window_chrome.cpp
        src/window_chrome.h
        src/application_icon_resolver.cpp
        src/application_icon_resolver.h
        src/memory_pie_chart.cpp
        src/memory_pie_chart.h
        src/memory_history_chart.cpp
        src/memory_history_chart.h
        src/process_details_dialog.cpp
        src/process_details_dialog.h
        src/window_tracker.cpp
        src/window_tracker.h
        src/window_list_parser.cpp
        src/window_list_parser.h
        src/memory_sampler.cpp
        src/memory_sampler.h
        src/monitor_policy.h
    )
    target_compile_options(memonitor_gui_tests PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wsign-conversion
    )
    target_include_directories(memonitor_gui_tests PRIVATE src)
    target_link_libraries(memonitor_gui_tests PRIVATE
        Qt6::Widgets
        Qt6::Concurrent
        Qt6::DBus
        Qt6::Test
    )
    add_test(NAME memonitor.gui_smoke COMMAND memonitor_gui_tests)
    set_tests_properties(memonitor.gui_smoke PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 900
    )
    find_program(DBUS_RUN_SESSION_EXECUTABLE dbus-run-session)
    if(DBUS_RUN_SESSION_EXECUTABLE)
        qt_add_executable(memonitor_window_tracker_tests
            tests/window_tracker_test.cpp
            src/window_tracker.cpp
            src/window_tracker.h
            src/window_list_parser.cpp
            src/window_list_parser.h
        )
        target_compile_options(memonitor_window_tracker_tests PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wconversion
            -Wsign-conversion
        )
        target_include_directories(memonitor_window_tracker_tests PRIVATE src)
        target_link_libraries(memonitor_window_tracker_tests PRIVATE Qt6::DBus Qt6::Test)
        add_test(NAME memonitor.window_tracker
            COMMAND ${DBUS_RUN_SESSION_EXECUTABLE} -- $<TARGET_FILE:memonitor_window_tracker_tests>
        )
        set_tests_properties(memonitor.window_tracker PROPERTIES
            ENVIRONMENT "MEMONITOR_TEST_WINDOW_TRACKER_BUS=1"
            TIMEOUT 30
        )
        add_test(NAME memonitor.notifications
            COMMAND ${DBUS_RUN_SESSION_EXECUTABLE} -- $<TARGET_FILE:memonitor_gui_tests>
                warningNotificationsSkipIntrospection
                warningNotificationsUsePlainTextAndRearm
                warningNotificationsRetryAfterTemporaryDeliveryFailure
        )
        set_tests_properties(memonitor.notifications PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;MEMONITOR_TEST_NOTIFICATION_BUS=1"
        )
    endif()
endif()

install(TARGETS memonitor RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS memonitor_gui_backend LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/memonitor)
install(FILES packaging/memonitor.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES README.md AGENTS.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(FILES docs/user-guide.md docs/development.md DESTINATION ${CMAKE_INSTALL_DOCDIR}/docs)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(CPACK_GENERATOR "DEB")
    set(CPACK_PACKAGE_NAME "memonitor")
    set(CPACK_PACKAGE_VENDOR "MemMonitor")
    set(CPACK_PACKAGE_CONTACT "MemMonitor contributors")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Native Qt memory monitor for Linux")
    set(CPACK_PACKAGE_DESCRIPTION "Monitor process PSS, swap, memory pressure and zram usage with a native Qt desktop interface.")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
    set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
    )
    set(CPACK_STRIP_FILES ON)
    set(CPACK_DEBIAN_FILE_NAME "DEB-DEFAULT")
    set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
    set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "qt6-qpa-plugins")
    set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-wayland")
    set(CPACK_DEBIAN_COMPRESSION_TYPE "xz")
    include(CPack)
endif()
