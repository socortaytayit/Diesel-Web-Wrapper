cmake_minimum_required(VERSION 3.21)
# The one place the version is set (the .exe, installer and release use it).
project(DieselMonitoring VERSION 2.0.1 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network Test)

# WebView2 SDK: headers and WebView2Loader.dll (downloaded once, checksum verified).
set(WEBVIEW2_DIR "" CACHE PATH "Unpacked Microsoft.Web.WebView2 NuGet package")
if(NOT WEBVIEW2_DIR)
  include(FetchContent)
  FetchContent_Declare(webview2
    URL https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.2903.40
    URL_HASH SHA256=ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74
    DOWNLOAD_NAME webview2.zip
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
  FetchContent_MakeAvailable(webview2)
  set(WEBVIEW2_DIR ${webview2_SOURCE_DIR})
endif()

configure_file(src/app.rc.in ${CMAKE_BINARY_DIR}/app.rc @ONLY)

add_library(core STATIC
  src/util.cpp src/util.h src/server.cpp src/server.h src/webview.cpp src/webview.h
  src/titlebar.cpp src/titlebar.h src/app.cpp src/app.h)
target_compile_definitions(core PUBLIC SOCOR_VERSION="${PROJECT_VERSION}" UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00)
target_include_directories(core PUBLIC src)
target_include_directories(core SYSTEM PRIVATE ${WEBVIEW2_DIR}/build/native/include)
target_compile_options(core PRIVATE -Wall -Wextra)
target_link_libraries(core PUBLIC Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network ole32 user32 dwmapi shell32)

add_executable(app WIN32 src/main.cpp resources/app.qrc ${CMAKE_BINARY_DIR}/app.rc)
set_target_properties(app PROPERTIES OUTPUT_NAME "Diesel Monitoring System")
target_link_libraries(app PRIVATE core)
add_custom_command(TARGET app POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
  ${WEBVIEW2_DIR}/build/native/x64/WebView2Loader.dll $<TARGET_FILE_DIR:app>)

enable_testing()
add_executable(tests tests/tests.cpp)
target_link_libraries(tests PRIVATE core Qt6::Test)
add_test(NAME tests COMMAND tests)
