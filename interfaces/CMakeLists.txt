# The C++ samples and testers: route_sample, gdl90_sample, nmea_sample, route_tester, gdl90_tester, nmea_tester.
#     cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#     cmake --build build --config Release
# Windows without all that: build-cpp.cmd
cmake_minimum_required(VERSION 3.16)
project(SkyTouchInterfaceSamples CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)
find_package(OpenSSL QUIET)         # only for routes over HTTPS

add_executable(route_sample RouteSync/cpp/sample.cpp)
add_executable(gdl90_sample GDL90/cpp/sample.cpp)
add_executable(nmea_sample NMEA/cpp/sample.cpp)
add_executable(route_tester RouteSync/cpp/tester.cpp)
add_executable(gdl90_tester GDL90/cpp/tester.cpp)
add_executable(nmea_tester NMEA/cpp/tester.cpp)
foreach(sample route_sample gdl90_sample nmea_sample route_tester gdl90_tester nmea_tester)
    target_link_libraries(${sample} PRIVATE Threads::Threads)
    if(WIN32)
        target_link_libraries(${sample} PRIVATE ws2_32)
    endif()
    if(MSVC)
        target_compile_options(${sample} PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${sample} PRIVATE -Wall -Wextra)
    endif()
endforeach()
if(OpenSSL_FOUND)
    foreach(route route_sample route_tester)
        target_compile_definitions(${route} PRIVATE SKYTOUCH_OPENSSL)
        target_link_libraries(${route} PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endforeach()
else()
    message(STATUS "OpenSSL not found: route_sample and route_tester speak HTTP only")
endif()
