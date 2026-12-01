cmake_minimum_required(VERSION 3.21)

project(hikvision-kiosk VERSION 1.0.6 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Core Gui Widgets)
find_package(PkgConfig REQUIRED)
pkg_check_modules(Swscale REQUIRED IMPORTED_TARGET libswscale)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
find_package(HikvisionSDK REQUIRED)
find_package(HikvisionSADP REQUIRED)

add_executable(hikvision-kiosk
    src/main.cpp
    src/app_config.cpp
    src/app_config.h
    src/hikvision_client.cpp
    src/hikvision_client.h
    src/device_discovery.cpp
    src/device_discovery.h
    src/device_search_dialog.cpp
    src/device_search_dialog.h
    src/main_window.cpp
    src/main_window.h
    src/video_pane.cpp
    src/video_pane.h
)

target_link_libraries(hikvision-kiosk PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    HikvisionSDK::HCNetSDK
    HikvisionSDK::PlayCtrl
    HikvisionSDK::SADP
    PkgConfig::Swscale
)

target_compile_definitions(hikvision-kiosk PRIVATE
    QT_NO_KEYWORDS
    HIKVISION_KIOSK_VERSION="${PROJECT_VERSION}"
)
set_target_properties(hikvision-kiosk PROPERTIES
    INSTALL_RPATH "/opt/hikvision/sdk/lib;/opt/hikvision/sdk/lib64;/opt/hikvision/sdk/lib/HCNetSDKCom;/opt/hikvision/sadp/lib"
)
target_compile_options(hikvision-kiosk PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>
)

include(GNUInstallDirs)
install(TARGETS hikvision-kiosk RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
