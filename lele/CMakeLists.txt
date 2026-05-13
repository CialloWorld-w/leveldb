cmake_minimum_required(VERSION 3.10)
project(hello_leveldb)

# 添加 LevelDB 的头文件路径
include_directories(${CMAKE_SOURCE_DIR}/../include)
# 添加 LevelDB 的库路径
link_directories(${CMAKE_SOURCE_DIR}/../build)

add_executable(hello_leveldb hello_leveldb.cpp)
target_link_libraries(hello_leveldb leveldb pthread)