cmake_minimum_required(VERSION 3.20)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS deployment version" FORCE)
endif()

project(ScrabbleEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

add_library(scrabble_engine
    src/board.cpp
    src/game.cpp
    src/lexicon.cpp
    src/move.cpp
    src/move_generator.cpp
    src/stochastic_bot.cpp
    src/tile.cpp
    src/tile_bag.cpp
)

target_include_directories(scrabble_engine
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(scrabble_engine PUBLIC cxx_std_20)
target_link_libraries(scrabble_engine PUBLIC Threads::Threads)

if(MSVC)
    target_compile_options(scrabble_engine PRIVATE /W4)
else()
    target_compile_options(scrabble_engine PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(scrabble_c_api SHARED src/c_api.cpp)
target_link_libraries(scrabble_c_api PRIVATE scrabble_engine)
target_include_directories(scrabble_c_api PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_executable(scrabble_cli apps/scrabble_cli.cpp)
target_link_libraries(scrabble_cli PRIVATE scrabble_engine)

add_executable(greedy_benchmark apps/greedy_benchmark.cpp)
target_link_libraries(greedy_benchmark PRIVATE scrabble_engine)

add_executable(self_play_data apps/self_play_data.cpp)
target_link_libraries(self_play_data PRIVATE scrabble_engine)

enable_testing()

add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE scrabble_engine)
target_compile_definitions(engine_tests PRIVATE TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
add_test(NAME engine_tests COMMAND engine_tests)
