cmake_minimum_required(VERSION 3.20)
project(ChessEngine CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(engine
    src/main.cpp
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

if(MSVC)
    target_compile_options(engine PRIVATE /W4)
else()
    target_compile_options(engine PRIVATE -Wall -Wextra)
endif()