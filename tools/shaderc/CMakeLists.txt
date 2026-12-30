cmake_minimum_required(VERSION 3.16)
project(cocoon_shaderc CXX)

if(NOT VITA)
  message(FATAL_ERROR "tools/shaderc must be built with VitaSDK toolchain")
endif()

include("${VITASDK}/share/vita.cmake" REQUIRED)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -O2")

add_executable(cocoon_shaderc src/main.cpp)
target_include_directories(cocoon_shaderc PRIVATE "${CMAKE_BINARY_DIR}")
target_link_libraries(cocoon_shaderc
  SceShaccCg_stub_weak
  SceIofilemgr_stub
  SceLibKernel_stub
  SceProcessmgr_stub
  SceSysmodule_stub
)

vita_create_self(eboot.bin cocoon_shaderc UNSAFE)
vita_create_vpk(cocoon_shaderc.vpk "CCNSDR001" eboot.bin
  VERSION "01.00"
  NAME "Cocoon ShaderC"
)
