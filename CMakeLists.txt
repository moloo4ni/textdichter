cmake_minimum_required(VERSION 3.21)
project(textdichter VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.7 REQUIRED COMPONENTS Widgets PrintSupport OPTIONAL_COMPONENTS LinguistTools Test)
qt_standard_project_setup(I18N_TRANSLATED_LANGUAGES ru)
# Qt adds $ORIGIN paths for bundled libraries; there are none to find.
unset(CMAKE_INSTALL_RPATH)

find_package(cmark CONFIG QUIET)
if(TARGET cmark::cmark)
    set(TEXTDICHTER_CMARK cmark::cmark)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(CMARK REQUIRED IMPORTED_TARGET libcmark)
    set(TEXTDICHTER_CMARK PkgConfig::CMARK)
endif()

# Everything but main(), shared by the application and the tests.
qt_add_library(textdichter_core STATIC
    src/backup.cpp src/backup.h
    src/banner.cpp src/banner.h
    src/bars.h
    src/editing.cpp src/editing.h
    src/findbar.cpp src/findbar.h
    src/formatting.cpp src/formatting.h
    src/highlighter.cpp src/highlighter.h
    src/lines.h
    src/mainwindow.cpp src/mainwindow.h
    src/markdown.cpp src/markdown.h
    src/textfile.cpp src/textfile.h
    src/views.cpp src/views.h
)
target_include_directories(textdichter_core PUBLIC src)
target_compile_definitions(textdichter_core PUBLIC TEXTDICHTER_VERSION="${PROJECT_VERSION}")
target_link_libraries(textdichter_core PUBLIC Qt6::Widgets Qt6::PrintSupport ${TEXTDICHTER_CMARK})

# WIN32 keeps Windows from opening a console window alongside the editor; on
# the other systems the property means nothing. Command-line output still
# works when captured or redirected, which the CI smokes check.
qt_add_executable(textdichter WIN32 src/main.cpp)
target_link_libraries(textdichter PRIVATE textdichter_core)
qt_add_resources(textdichter icons PREFIX /icons BASE data/icons FILES data/icons/textdichter.svg)

if(Qt6LinguistTools_FOUND)
    qt_add_translations(textdichter SOURCE_TARGETS textdichter textdichter_core TS_FILE_DIR translations)
else()
    message(WARNING "Qt6 LinguistTools not found: building without translations")
endif()

include(CTest)
if(BUILD_TESTING AND Qt6Test_FOUND)
    qt_add_executable(textdichter_tests tests/tests.cpp)
    target_link_libraries(textdichter_tests PRIVATE textdichter_core Qt6::Test)
    target_compile_definitions(textdichter_tests PRIVATE TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
    add_test(NAME textdichter_tests COMMAND textdichter_tests)
    set_tests_properties(textdichter_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

include(GNUInstallDirs)
install(TARGETS textdichter)
install(FILES data/textdichter.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/icons/textdichter.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
