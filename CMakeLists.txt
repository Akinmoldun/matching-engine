cmake_minimum_required(VERSION 3.20)
project(matching-engine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

function(me_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
        )
    endif()
endfunction()

include(FetchContent)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.14.0
)
FetchContent_MakeAvailable(googletest)

set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    benchmark
    GIT_REPOSITORY https://github.com/google/benchmark.git
    GIT_TAG v1.8.3
)
FetchContent_MakeAvailable(benchmark)

enable_testing()

add_library(matching_engine
    src/cli.cpp
    src/money/money.cpp
    src/order/order.cpp
    src/book/price_level.cpp
    src/book/order_book.cpp
    src/matching/engine.cpp
    src/events/event.cpp
    src/events/log.cpp
    src/gateway/queue.cpp
    src/engine/sharded_engine.cpp
    src/feed/csv_feed.cpp
)
target_include_directories(matching_engine PUBLIC include)
me_enable_warnings(matching_engine)

add_executable(matching_engine_main src/main.cpp)
target_link_libraries(matching_engine_main PRIVATE matching_engine)
me_enable_warnings(matching_engine_main)

add_executable(matching_engine_tests tests/main_test.cpp tests/feature_test.cpp)
target_link_libraries(matching_engine_tests PRIVATE matching_engine GTest::gtest_main)
add_test(NAME matching_engine_tests COMMAND matching_engine_tests)
me_enable_warnings(matching_engine_tests)

add_executable(matching_engine_bench benches/bench_main.cpp)
target_link_libraries(matching_engine_bench PRIVATE matching_engine benchmark::benchmark)
me_enable_warnings(matching_engine_bench)
