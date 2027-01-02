cmake_minimum_required(VERSION 3.20)
project(ChessEngine CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Warnings on, for everything built here.
if(MSVC)
    add_compile_options(/W4)
    # Use the instructions of processors from about 2013 on: faster bit counting,
    # and 16 numbers at once for the neural network.
    add_compile_options(/arch:AVX2)
else()
    add_compile_options(-Wall -Wextra)
endif()

# A Debug build checks for bugs at every step, which makes the engine about 8
# times slower. For the programs that do a lot of thinking that's a waste, so
# these are always built for speed, whatever you choose in Visual Studio. To
# step through the engine in the debugger, set FAST_ENGINE to OFF.
option(FAST_ENGINE "Build the engine for speed in Debug builds too" ON)
if(MSVC)
    # Take Debug's own settings out, and then give each target what it needs.
    string(REGEX REPLACE "[/-](MDd|Od|Ob0|RTC1)" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    add_compile_options("$<$<CONFIG:Debug>:$<IF:$<BOOL:$<TARGET_PROPERTY:FAST>>,/O2;/Ob2;/DNDEBUG,/Od;/Ob0;/RTC1>>")
endif()
function(make_fast)
    set_target_properties(${ARGN} PROPERTIES FAST ON MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
endfunction()

# The engine's code, compiled once into a library that the engine program,
# the tests and the match tool all share.
# The neural network, as a C++ file made from src/network.nnue: cmake/network.cmake.
set(NETWORK_FILE ${CMAKE_SOURCE_DIR}/src/network.nnue)
if(NOT EXISTS ${NETWORK_FILE})
    set(NETWORK_NEEDED "")
else()
    set(NETWORK_NEEDED ${NETWORK_FILE})
endif()
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/network_data.cpp
    COMMAND ${CMAKE_COMMAND} -DINPUT=${NETWORK_FILE} -DOUTPUT=${CMAKE_BINARY_DIR}/network_data.cpp -P ${CMAKE_SOURCE_DIR}/cmake/network.cmake
    DEPENDS ${NETWORK_NEEDED} ${CMAKE_SOURCE_DIR}/cmake/network.cmake)
set(CORE_FILES
    ${CMAKE_BINARY_DIR}/network_data.cpp
    src/network.cpp
    src/board.cpp
    src/bitboard.cpp
    src/movegen.cpp
    src/perft.cpp
    src/notation.cpp
    src/psqt.cpp
    src/evaluate.cpp
    src/search.cpp
    src/tt.cpp
    src/game.cpp
    src/pgn.cpp
    src/review.cpp
    src/openings.cpp
    src/levels.cpp
    src/tactics.cpp
    src/explain.cpp
    src/plan.cpp
    src/purpose.cpp
    src/quiet.cpp
    src/why_lost.cpp
    src/pass_test.cpp
    src/game_study.cpp
    src/habits.cpp
    src/position_facts.cpp
    src/move_facts.cpp
    src/theme.cpp
    src/plan_story.cpp
    src/plan_why.cpp
    src/commentary.cpp
    src/line_words.cpp
    src/move_paths.cpp
    src/sights.cpp
    src/structures.cpp
    src/swaps.cpp
    src/key_pieces.cpp
    src/key_target.cpp
    src/whole_plan.cpp
    src/back_rank.cpp
    src/trip.cpp
    src/their_plan.cpp
    src/sure_things.cpp
    src/king_first.cpp
    src/king_danger.cpp
    src/key_file.cpp
    src/use_strength.cpp
    src/build_up.cpp
    src/sacrifice.cpp
    src/king_view.cpp
    src/recap.cpp
    src/squares.cpp
    src/causes.cpp
    src/events.cpp
    src/reasons.cpp
    src/setup.cpp
    src/board_labels.cpp
    src/board_study.cpp
    src/label_links.cpp
    src/imbalance.cpp
    src/balance_story.cpp
    src/dream.cpp
    src/dream_facts.cpp
    src/ways.cpp
    src/clues.cpp
    src/teamwork.cpp
    src/finder.cpp
    src/patterns.cpp
    src/vision.cpp
    src/meanings.cpp
)
add_library(chess_core STATIC ${CORE_FILES})
target_include_directories(chess_core PUBLIC src)

# The same code built for speed, for the fast programs: in a Debug build it has
# to be compiled a second time, because fast and slow code can't be mixed in
# one program. Otherwise it's just another name for the library above.
if(MSVC AND FAST_ENGINE AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(BUILD_FAST_CORE ON)
    add_library(fast_core STATIC ${CORE_FILES})
    target_include_directories(fast_core PUBLIC src)
    make_fast(fast_core)
else()
    add_library(fast_core ALIAS chess_core)
endif()
# A program on top of it.
function(add_fast_program name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE fast_core)
    if(BUILD_FAST_CORE)
        make_fast(${name})
    endif()
endfunction()

# The engine: reads UCI and debug commands from the console.
add_fast_program(engine src/main.cpp)

# Tests. Run them after changing anything (each prints "all checks passed"),
# one by one or all together with ctest.
enable_testing()
add_executable(test_board tests/test_board.cpp)
target_link_libraries(test_board PRIVATE chess_core)
add_test(NAME board COMMAND test_board)
add_executable(test_search tests/test_search.cpp)
target_link_libraries(test_search PRIVATE chess_core)
add_test(NAME search COMMAND test_search)
add_fast_program(test_network tests/test_network.cpp)
add_test(NAME network COMMAND test_network)
add_executable(test_eval tests/test_eval.cpp)
target_link_libraries(test_eval PRIVATE chess_core)
add_test(NAME eval COMMAND test_eval)
add_executable(test_pgn tests/test_pgn.cpp)
target_link_libraries(test_pgn PRIVATE chess_core)
add_test(NAME pgn COMMAND test_pgn)
add_executable(test_review tests/test_review.cpp)
target_link_libraries(test_review PRIVATE chess_core)
add_test(NAME review COMMAND test_review)
add_executable(test_play tests/test_play.cpp)
target_link_libraries(test_play PRIVATE chess_core)
add_test(NAME play COMMAND test_play)
add_executable(test_tactics tests/test_tactics.cpp)
target_link_libraries(test_tactics PRIVATE chess_core)
add_test(NAME tactics COMMAND test_tactics)
add_executable(test_explain tests/test_explain.cpp)
target_link_libraries(test_explain PRIVATE chess_core)
add_test(NAME explain COMMAND test_explain)
add_executable(test_plan tests/test_plan.cpp)
target_link_libraries(test_plan PRIVATE chess_core)
add_test(NAME plan COMMAND test_plan)
add_executable(test_squares tests/test_squares.cpp)
target_link_libraries(test_squares PRIVATE chess_core)
add_test(NAME squares COMMAND test_squares)
add_executable(test_causes tests/test_causes.cpp)
target_link_libraries(test_causes PRIVATE chess_core)
add_test(NAME causes COMMAND test_causes)
add_executable(test_events tests/test_events.cpp)
target_link_libraries(test_events PRIVATE chess_core)
add_test(NAME events COMMAND test_events)
add_executable(test_reasons tests/test_reasons.cpp)
target_link_libraries(test_reasons PRIVATE chess_core)
add_test(NAME reasons COMMAND test_reasons)
add_executable(test_purpose tests/test_purpose.cpp)
target_link_libraries(test_purpose PRIVATE chess_core)
add_test(NAME purpose COMMAND test_purpose)

add_executable(test_why_lost tests/test_why_lost.cpp)
target_link_libraries(test_why_lost PRIVATE chess_core)
add_test(NAME why_lost COMMAND test_why_lost)

add_executable(test_pass_test tests/test_pass_test.cpp)
target_link_libraries(test_pass_test PRIVATE chess_core)
add_test(NAME pass_test COMMAND test_pass_test)
# (It thinks about whole games, so it is built for speed.)
add_fast_program(test_habits tests/test_habits.cpp)
add_test(NAME habits COMMAND test_habits)
add_fast_program(test_commentary tests/test_commentary.cpp)
add_test(NAME commentary COMMAND test_commentary)
add_fast_program(test_plan_story tests/test_plan_story.cpp)
add_test(NAME plan_story COMMAND test_plan_story)
add_fast_program(test_labels tests/test_labels.cpp)
add_test(NAME labels COMMAND test_labels)
add_fast_program(test_king_view tests/test_king_view.cpp)
add_test(NAME king_view COMMAND test_king_view)
add_fast_program(test_balance tests/test_balance.cpp)
add_test(NAME balance COMMAND test_balance)
add_fast_program(test_recap tests/test_recap.cpp)
add_test(NAME recap COMMAND test_recap)
add_fast_program(test_vision tests/test_vision.cpp)
add_test(NAME vision COMMAND test_vision)
# Several pieces, one plan: what every game brings, and who isn't playing yet
add_fast_program(test_teamwork tests/test_teamwork.cpp)
add_test(NAME teamwork COMMAND test_teamwork)
add_fast_program(test_patterns tests/test_patterns.cpp)
add_test(NAME patterns COMMAND test_patterns)
add_fast_program(test_move_paths tests/test_move_paths.cpp)
add_test(NAME move_paths COMMAND test_move_paths)
add_fast_program(test_sights tests/test_sights.cpp)
add_test(NAME sights COMMAND test_sights)
add_fast_program(test_structures tests/test_structures.cpp)
add_test(NAME structures COMMAND test_structures)
add_fast_program(test_swaps tests/test_swaps.cpp)
add_test(NAME swaps COMMAND test_swaps)
add_fast_program(test_key_pieces tests/test_key_pieces.cpp)
add_test(NAME key_pieces COMMAND test_key_pieces)
add_fast_program(test_key_target tests/test_key_target.cpp)
add_test(NAME key_target COMMAND test_key_target)
add_fast_program(test_king_first tests/test_king_first.cpp)
add_test(NAME king_first COMMAND test_king_first)
add_fast_program(test_king_danger tests/test_king_danger.cpp)
add_test(NAME king_danger COMMAND test_king_danger)
add_fast_program(test_their_plan tests/test_their_plan.cpp)
add_test(NAME their_plan COMMAND test_their_plan)
add_fast_program(test_whole_plan tests/test_whole_plan.cpp)
add_test(NAME whole_plan COMMAND test_whole_plan)
add_fast_program(test_build_up tests/test_build_up.cpp)
add_test(NAME build_up COMMAND test_build_up)
add_fast_program(test_finder tests/test_finder.cpp)
add_test(NAME finder COMMAND test_finder)
add_executable(test_setup tests/test_setup.cpp)
target_link_libraries(test_setup PRIVATE chess_core)
add_test(NAME setup COMMAND test_setup)

# Writes the opening book the match tool plays from (tools/openings.txt).
add_fast_program(make_book tools/make_book.cpp)

# Tuning the evaluation: datagen plays the engine against itself and saves
# positions with each game's result; tune fits the evaluation's numbers to
# them and writes a new eval_values.h.
add_fast_program(nnue_data tools/nnue_data.cpp)
add_fast_program(aim_lines tools/aim_lines.cpp)
add_fast_program(aim_check tools/aim_check.cpp)
add_fast_program(glance_check tools/glance_check.cpp)
add_fast_program(datagen tools/datagen.cpp)
add_fast_program(tune tools/tune.cpp)

# Measures the tactic detector (src/tactics.h) against the Lichess puzzle
# database, which has to be downloaded first (see the top of the file).
add_fast_program(tactics_check tools/tactics_check.cpp)
# ... and the review's explanations around it: engine line, cut, names.
add_fast_program(explain_check tools/explain_check.cpp)
# ... and the game plan (src/plan.h): plan_lines lets the engine play many
# positions out (slow), plan_check compares the plans with that.
add_fast_program(plan_lines tools/plan_lines.cpp)
add_fast_program(plan_check tools/plan_check.cpp)
add_fast_program(purpose_check tools/purpose_check.cpp)
add_fast_program(quiet_check tools/quiet_check.cpp)
# ... and the habits (src/habits.h): study_games works through the games of many
# players (slow), habit_check then compares the halves of each one's games, and
# study_check compares what is said about each mistake with Stockfish.
add_fast_program(study_games tools/study_games.cpp)
add_fast_program(study_check tools/study_check.cpp)
add_fast_program(habit_check tools/habit_check.cpp)
# What the explanation of a position says (src/commentary.h), checked with Stockfish.
add_fast_program(commentary_check tools/commentary_check.cpp)
# ... what the Plan tab tells (src/plan_story.h), and its targets (src/theme.h).
add_fast_program(story_check tools/story_check.cpp)
add_fast_program(theme_check tools/theme_check.cpp)
# ... the words that pieces and squares get (src/board_labels.h, src/board_study.h).
add_fast_program(label_check tools/label_check.cpp)
add_fast_program(link_check tools/link_check.cpp)
add_fast_program(imbalance_fit tools/imbalance_fit.cpp)
add_fast_program(balance_check tools/balance_check.cpp)
add_fast_program(recap_check tools/recap_check.cpp)
add_fast_program(break_check tools/break_check.cpp)
add_fast_program(attack_check tools/attack_check.cpp)
add_fast_program(sacrifice_check tools/sacrifice_check.cpp)
add_fast_program(king_check tools/king_check.cpp)
add_fast_program(trade_check tools/trade_check.cpp)
add_fast_program(small_facts_check tools/small_facts_check.cpp)
add_fast_program(best_move_check tools/best_move_check.cpp)
# ... what lies behind the next move (src/ways.h, src/dream.h).
add_fast_program(ways_check tools/ways_check.cpp)
add_fast_program(clue_check tools/clue_check.cpp)
add_fast_program(team_check tools/team_check.cpp)
add_fast_program(finder_check tools/finder_check.cpp)
add_fast_program(sights_check tools/sights_check.cpp)
add_fast_program(structure_check tools/structure_check.cpp)
add_fast_program(swap_check tools/swap_check.cpp)
add_fast_program(key_check tools/key_check.cpp)
add_fast_program(target_check tools/target_check.cpp)
add_fast_program(strength_check tools/strength_check.cpp)
add_fast_program(whole_check tools/whole_check.cpp)
add_fast_program(build_check tools/build_check.cpp)
add_fast_program(pattern_study tools/pattern_study.cpp)
add_fast_program(pattern_proof tools/pattern_proof.cpp)
add_fast_program(dream_fit tools/dream_fit.cpp)
add_fast_program(dream_check tools/dream_check.cpp)
# ... and which patterns on the board (src/causes.h) go with which ideas.
add_fast_program(cause_study tools/cause_study.cpp)
add_fast_program(cause_model tools/cause_model.cpp)
add_fast_program(cause_test tools/cause_test.cpp)
add_fast_program(cause_together tools/cause_together.cpp)

# Plays two engines against each other, to measure whether a change helps.
# Windows only: it starts the engines as separate programs. It reads its
# openings from openings.txt next to it, copied here from tools/.
if(WIN32)
    add_fast_program(match tools/match.cpp)
    # What both our engine and Stockfish make of real mistakes (slow), for
    # checking the review's explanations against another engine.
    add_fast_program(mistake_lines tools/mistake_lines.cpp)
    add_fast_program(mistake_check tools/mistake_check.cpp)
    if(EXISTS ${CMAKE_SOURCE_DIR}/tools/openings.txt)
        configure_file(tools/openings.txt ${CMAKE_BINARY_DIR}/openings.txt COPYONLY)
    endif()
endif()

# The app: a window on top of chess_core, made with Qt (https://www.qt.io).
# Without Qt, everything else still builds and this part is skipped.
option(BUILD_GUI "Build the app, if Qt is installed" ON)
if(BUILD_GUI)
    # Also look where Qt is normally installed on Windows. To use one that is
    # somewhere else, set CMAKE_PREFIX_PATH to its folder.
    if(MSVC)
        file(GLOB QT_FOLDERS "C:/Qt/6.*/msvc*_64")
        list(APPEND CMAKE_PREFIX_PATH ${QT_FOLDERS})
    endif()
    find_package(Qt6 6.8 QUIET COMPONENTS Widgets Network)
    if(Qt6_FOUND)
        # The window and its parts, in a library so that the app and its test
        # can share them.
        add_library(chess_ui STATIC
            gui/main_window.cpp gui/main_window.h
            gui/board_widget.cpp gui/board_widget.h
            gui/pieces.cpp gui/pieces.h
            gui/looks.cpp gui/looks.h
            gui/touches.cpp gui/touches.h
            gui/tab_strip.cpp gui/tab_strip.h
            gui/moves_widget.cpp gui/moves_widget.h
            gui/eval_bar.cpp gui/eval_bar.h
            gui/engine.cpp gui/engine.h
            gui/reviewer.cpp gui/reviewer.h
            gui/explainer.cpp gui/explainer.h
            gui/quiet_explainer.cpp gui/quiet_explainer.h
            gui/studier.cpp gui/studier.h
            gui/habit_panel.cpp gui/habit_panel.h
            gui/habit_book.cpp gui/habit_book.h
            gui/planner.cpp gui/planner.h
            gui/move_explainer.cpp gui/move_explainer.h
            gui/plan_panel.cpp gui/plan_panel.h
            gui/board_tags.cpp gui/board_tags.h
            gui/line_label.h
            gui/glide.h
            gui/cards.h
            gui/review_graph.cpp gui/review_graph.h
            gui/player_bar.cpp gui/player_bar.h
            gui/style.cpp gui/style.h
            gui/online.cpp gui/online.h
            gui/account_dialog.cpp gui/account_dialog.h
            gui/setup_dialog.cpp gui/setup_dialog.h
        )
        target_include_directories(chess_ui PUBLIC gui)
        target_link_libraries(chess_ui PUBLIC chess_core Qt6::Widgets Qt6::Network)
        # AUTOMOC: Qt's "moc" program writes the extra code behind Q_OBJECT.
        # It only reads the window's own headers, so it needn't wait for the
        # engine's code to be built first (AUTOGEN_ORIGIN_DEPENDS OFF): the two
        # are built at the same time.
        set_target_properties(chess_ui PROPERTIES AUTOMOC ON AUTOGEN_ORIGIN_DEPENDS OFF)
        # Qt's headers are huge, and reading them took most of the time for each
        # file. These are read once and kept ready for all of the window's files.
        # (Each file still includes what it uses. Not <QtWidgets>, which has them
        # all: it brings in windows.h too.)
        target_precompile_headers(chess_ui PRIVATE
            <algorithm> <cmath> <functional> <map> <optional> <string> <unordered_map> <vector>
            <QApplication> <QColor> <QComboBox> <QDialog> <QFile> <QGridLayout> <QHBoxLayout>
            <QLabel> <QLineEdit> <QMainWindow> <QMouseEvent> <QObject> <QPainter> <QPainterPath>
            <QPixmap> <QPushButton> <QScrollArea> <QScrollBar> <QSettings> <QString> <QStringList>
            <QTextBlock> <QTextDocument> <QThread> <QTimer> <QVBoxLayout> <QWidget>)
        # No short names for Qt's keywords (slots, emit, ...): the engine uses
        # some of those words itself.
        target_compile_definitions(chess_ui PUBLIC QT_NO_KEYWORDS)

        # WIN32: a window program, so no console opens with it.
        # app.rc gives the program its icon.
        add_executable(chess_gui WIN32 gui/main.cpp gui/app.rc)
        target_link_libraries(chess_gui PRIVATE chess_ui)
        # The app runs the engine as a separate program, from its own folder,
        # so building the app builds the engine too.
        add_dependencies(chess_gui engine)
        # The app needs Qt's DLLs next to it; Qt's own tool copies them there.
        if(WIN32)
            add_custom_command(TARGET chess_gui POST_BUILD
                COMMAND Qt6::windeployqt --verbose 0 --no-translations --no-compiler-runtime
                        --no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler $<TARGET_FILE:chess_gui>)
        endif()

        # Clicks and drags in the window, without showing it. It uses the DLLs
        # copied for the app, so the app is built first.
        add_executable(test_gui tests/test_gui.cpp)
        target_link_libraries(test_gui PRIVATE chess_ui)
        add_dependencies(test_gui chess_gui)
        add_test(NAME gui COMMAND test_gui)
    else()
        message(STATUS "Qt not found: skipping the app (chess_gui)")
    endif()
endif()
