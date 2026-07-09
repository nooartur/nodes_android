cmake_minimum_required(VERSION 3.22.1)

project(node_android_core LANGUAGES CXX)

add_library(node_android_core SHARED
    android_node_bridge.cpp
    ../../../../core/android_core.cpp
)

target_include_directories(node_android_core PRIVATE
    ../../../../
    ../../../../core
)

target_compile_features(node_android_core PRIVATE cxx_std_20)

find_library(log-lib log)

target_link_libraries(node_android_core
    ${log-lib}
)
