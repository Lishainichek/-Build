cmake_minimum_required(VERSION 3.16)
project(VyshBuild LANGUAGES CXX)

find_package(Threads REQUIRED)
find_package(LibArchive REQUIRED)

add_executable(store src/store.cpp)
add_executable(analyze src/analyze.cpp src/build_check.cpp)
add_executable(gateway src/gateway.cpp)

foreach(service store analyze gateway)
    target_compile_features(${service} PRIVATE cxx_std_17)
    target_include_directories(${service} SYSTEM PRIVATE third_party)
    target_link_libraries(${service} PRIVATE Threads::Threads)
    target_compile_options(${service} PRIVATE -Wall -Wextra -Wpedantic)
endforeach()

target_link_libraries(analyze PRIVATE LibArchive::LibArchive)
