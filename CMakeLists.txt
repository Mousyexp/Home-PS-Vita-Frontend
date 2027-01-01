cmake_minimum_required(VERSION 3.16)

# Single source of truth for application display name and Vita identity
set(APP_DISPLAY_NAME "Cocoon" CACHE STRING "User-facing launcher display name")
set(APP_TITLE_ID     "COCOON001" CACHE STRING "PS Vita 9-character Title ID")
set(APP_VERSION      "00.51" CACHE STRING "PS Vita SFO version (MM.mm)")
option(COCOON_DEFAULT_MOCK_MODE "Start in Mock Mode by default (useful for Vita3K daily testing)" OFF)

project(cocoon-vita LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(COCOON_DEFAULT_MOCK_MODE)
  set(COCOON_DEFAULT_MOCK_MODE_BOOL "true")
else()
  set(COCOON_DEFAULT_MOCK_MODE_BOOL "false")
endif()

configure_file(
  "${CMAKE_SOURCE_DIR}/src/core/config.hpp.in"
  "${CMAKE_BINARY_DIR}/generated/core/config.hpp"
  @ONLY
)

set(CORE_SOURCES
  src/data/state_store.cpp
  src/data/sfo_parser.cpp
  src/data/psp_media.cpp
  src/data/trophy_reader.cpp
  src/data/presets.cpp
  src/data/player_overrides.cpp
  src/data/custom_folders.cpp
  src/data/rom_scanner.cpp
  src/data/adrenaline_boot.cpp
  src/data/user_meta.cpp
  src/data/library.cpp
  src/net/http_client.cpp
  src/net/scraper.cpp
  src/net/silk_pod.cpp
  src/theme/theme_loader.cpp
  src/platform/return_plugins.cpp
  src/render/image_loader.cpp
  src/render/async_image_loader.cpp
  src/render/font_atlas.cpp
  src/ui/launcher_app.cpp
  src/ui/home_widgets.cpp
)

if(VITA)
  include("${VITASDK}/share/vita.cmake" REQUIRED)

  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -O2 -ffunction-sections -fdata-sections")
  set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--gc-sections")

  add_executable(${PROJECT_NAME}
    src/main.cpp
    ${CORE_SOURCES}
    src/platform/vita_platform.cpp
    src/render/gxm_renderer.cpp
  )

  target_include_directories(${PROJECT_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_BINARY_DIR}/generated"
    "${VITASDK}/arm-vita-eabi/include/freetype2"
  )

  target_compile_definitions(${PROJECT_NAME} PRIVATE CURL_STATICLIB)

  target_link_libraries(${PROJECT_NAME}
    vita2d
    freetype
    png
    jpeg
    curl
    ssl
    crypto
    zstd
    z
    bz2
    m
    pthread
    SceDisplay_stub
    SceGxm_stub
    SceSysmodule_stub
    SceSysmem_stub
    SceCommonDialog_stub
    SceSqlite_stub
    SceAVConfig_stub
    SceCtrl_stub
    SceTouch_stub
    SceAppMgr_stub
    SceAppUtil_stub
    ScePower_stub
    SceRtc_stub
    SceNet_stub
    SceNetCtl_stub
    SceAudio_stub
    SceIofilemgr_stub
    SceKernelThreadMgr_stub
    SceKernelModulemgr_stub
    SceProcessmgr_stub
    SceLibKernel_stub
  )

  # VitaShell auth ID allows sceAppMgrLaunchAppByUri without error 0x80802026
  set(VITA_MAKE_FSELF_FLAGS "${VITA_MAKE_FSELF_FLAGS} -a 0x2808000000000000")
  set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d PARENTAL_LEVEL=1")

  # vita-pack-vpk supports directory inputs. Passing hundreds of absolute
  # filenames exceeds the Windows command line limit. Track changes separately.
  file(GLOB_RECURSE ASSET_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/assets/*")

  file(GLOB GXP_FILES RELATIVE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/shaders/gxp/*.gxp")
  foreach(g ${GXP_FILES})
    list(APPEND VPK_ASSET_ARGS FILE "${CMAKE_SOURCE_DIR}/${g}" "${g}")
  endforeach()

  vita_create_self(eboot.bin ${PROJECT_NAME} UNSAFE)
  vita_create_vpk(${PROJECT_NAME}.vpk "${APP_TITLE_ID}" eboot.bin
    VERSION "${APP_VERSION}"
    NAME "${APP_DISPLAY_NAME}"
    FILE "${CMAKE_SOURCE_DIR}/sce_sys/icon0.png" sce_sys/icon0.png
    FILE "${CMAKE_SOURCE_DIR}/sce_sys/livearea/contents/bg.png" sce_sys/livearea/contents/bg.png
    FILE "${CMAKE_SOURCE_DIR}/sce_sys/livearea/contents/startup.png" sce_sys/livearea/contents/startup.png
    FILE "${CMAKE_SOURCE_DIR}/sce_sys/livearea/contents/template.xml" sce_sys/livearea/contents/template.xml
    FILE "${CMAKE_SOURCE_DIR}/assets" assets
    ${VPK_ASSET_ARGS}
  )
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.vpk.out"
    APPEND DEPENDS ${ASSET_FILES})
else()
  # Desktop OpenGL 3.3 Core build (960x544 preview + unit tests)
  find_package(SDL2 REQUIRED)
  find_package(OpenGL REQUIRED)
  find_package(Freetype REQUIRED)
  find_package(PNG REQUIRED)
  find_package(JPEG REQUIRED)
  find_package(ZLIB REQUIRED)
  find_package(Threads REQUIRED)

  add_executable(${PROJECT_NAME}
    src/main.cpp
    ${CORE_SOURCES}
    src/platform/desktop_platform.cpp
    src/render/gl3_renderer.cpp
  )

  target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra -O2)
  target_include_directories(${PROJECT_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_BINARY_DIR}/generated"
    ${SDL2_INCLUDE_DIRS}
    ${FREETYPE_INCLUDE_DIRS}
  )
  target_link_libraries(${PROJECT_NAME} PRIVATE
    ${SDL2_LIBRARIES}
    OpenGL::GL
    Freetype::Freetype
    PNG::PNG
    JPEG::JPEG
    ZLIB::ZLIB
    Threads::Threads
  )

  enable_testing()
  add_executable(cocoon_tests
    tests/test_core.cpp
    src/data/state_store.cpp
    src/data/sfo_parser.cpp
    src/data/psp_media.cpp
    src/data/presets.cpp
    src/data/player_overrides.cpp
    src/data/custom_folders.cpp
    src/data/rom_scanner.cpp
    src/data/adrenaline_boot.cpp
    src/data/user_meta.cpp
    src/data/library.cpp
    src/net/http_client.cpp
    src/net/scraper.cpp
    src/net/silk_pod.cpp
    src/theme/theme_loader.cpp
    src/platform/return_plugins.cpp
  )
  target_compile_options(cocoon_tests PRIVATE -Wall -Wextra)
  target_include_directories(cocoon_tests PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_BINARY_DIR}/generated"
  )
  target_link_libraries(cocoon_tests PRIVATE ZLIB::ZLIB Threads::Threads)
  add_test(NAME cocoon_tests COMMAND cocoon_tests)

  # Input and layout tests use a recording renderer and a mock platform.
  set(HOME_TEST_SOURCES ${CORE_SOURCES})
  list(REMOVE_ITEM HOME_TEST_SOURCES src/render/image_loader.cpp src/render/font_atlas.cpp)
  add_executable(home_tests tests/test_home.cpp ${HOME_TEST_SOURCES})
  target_include_directories(home_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_BINARY_DIR}/generated")
  target_link_libraries(home_tests PRIVATE ZLIB::ZLIB Threads::Threads)
  add_test(NAME home_tests COMMAND home_tests WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
endif()
