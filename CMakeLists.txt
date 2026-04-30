cmake_minimum_required(VERSION 3.10)
project(BMCacheSystem)

# 指定 C++11 标准
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 构建类型：Debug 带调试符号，Release 优化
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    add_compile_options(-O3)
elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_compile_options(-g -O0)
endif()

# 开启警告
if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(-Wall -Wextra)
endif()

# 包含头文件目录
include_directories(include)

# 查找系统线程库 (解决 undefined reference to pthread_create)
set(CMAKE_THREAD_PREFER_PTHREAD TRUE)
set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads REQUIRED)

# --- 定义两个独立的可执行文件 ---

# 1. 功能测试入口 (只包含 src/main.cpp)
if(EXISTS "${CMAKE_SOURCE_DIR}/src/main.cpp")
    add_executable(BMCacheSystem src/main.cpp)
    # 链接线程库
    target_link_libraries(BMCacheSystem PRIVATE Threads::Threads)
endif()

# 2. 性能测试入口 (只包含 src/test_performance.cpp)
if(EXISTS "${CMAKE_SOURCE_DIR}/src/test_performance.cpp")
    add_executable(PerformanceTest src/test_performance.cpp)
    # 链接线程库
    target_link_libraries(PerformanceTest PRIVATE Threads::Threads)
endif()