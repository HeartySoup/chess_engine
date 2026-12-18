cmake_minimum_required(VERSION 3.20)
project(ChessEngine CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Warnings on, for everything built here.
if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(-Wall -Wextra)
endif()

# The engine's code, compiled once into a library that the engine program,
# the tests and the match tool all share.
add_library(chess_core STATIC
    src/board.cpp
    src/bitboard.cpp
    src/movegen.cpp
    src/perft.cpp
    src/notation.cpp
    src/psqt.cpp
    src/evaluate.cpp
    src/search.cpp
    src/tt.cpp
)
target_include_directories(chess_core PUBLIC src)

# The engine: reads UCI and debug commands from the console.
add_executable(engine src/main.cpp)
target_link_libraries(engine PRIVATE chess_core)

# Tests. Run them after changing anything (each prints "all checks passed"),
# one by one or all together with ctest.
enable_testing()
add_executable(test_board tests/test_board.cpp)
target_link_libraries(test_board PRIVATE chess_core)
add_test(NAME board COMMAND test_board)
add_executable(test_search tests/test_search.cpp)
target_link_libraries(test_search PRIVATE chess_core)
add_test(NAME search COMMAND test_search)
add_executable(test_eval tests/test_eval.cpp)
target_link_libraries(test_eval PRIVATE chess_core)
add_test(NAME eval COMMAND test_eval)

# Writes the opening book the match tool plays from (tools/openings.txt).
add_executable(make_book tools/make_book.cpp)
target_link_libraries(make_book PRIVATE chess_core)

# Tuning the evaluation: datagen plays the engine against itself and saves
# positions with each game's result; tune fits the evaluation's numbers to
# them and writes a new eval_values.h.
add_executable(datagen tools/datagen.cpp)
target_link_libraries(datagen PRIVATE chess_core)
add_executable(tune tools/tune.cpp)
target_link_libraries(tune PRIVATE chess_core)

# Plays two engines against each other, to measure whether a change helps.
# Windows only: it starts the engines as separate programs. It reads its
# openings from openings.txt next to it, copied here from tools/.
if(WIN32)
    add_executable(match tools/match.cpp)
    target_link_libraries(match PRIVATE chess_core)
    if(EXISTS ${CMAKE_SOURCE_DIR}/tools/openings.txt)
        configure_file(tools/openings.txt ${CMAKE_BINARY_DIR}/openings.txt COPYONLY)
    endif()
endif()
