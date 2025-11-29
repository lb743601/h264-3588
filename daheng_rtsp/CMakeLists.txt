cmake_minimum_required(VERSION 3.10)
project(daheng_rtsp_server CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 添加编译选项
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -O2")

# 包含目录
include_directories(
    ${PROJECT_SOURCE_DIR}/include
    /usr/local/include
)

# 链接目录
link_directories(
    /usr/local/lib
    /usr/lib
)

# 查找pthread
find_package(Threads REQUIRED)

# 源文件
set(SOURCES
    src/main.cpp
    src/gx_capture.cpp
    src/mpp_encoder.cpp
    src/rtsp_server.cpp
)

# 生成可执行文件
add_executable(daheng_rtsp_server ${SOURCES})

# 链接库
target_link_libraries(daheng_rtsp_server
    rockchip_mpp
    gxiapi
    Threads::Threads
)

# 安装规则
install(TARGETS daheng_rtsp_server DESTINATION bin)

# 打印配置信息
message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "C++ compiler: ${CMAKE_CXX_COMPILER}")
message(STATUS "C++ flags: ${CMAKE_CXX_FLAGS}")
