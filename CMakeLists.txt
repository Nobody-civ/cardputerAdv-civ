# NOTE: written for the CardputerZero AppBuilder flow; the Makefile is what I tested with.
cmake_minimum_required(VERSION 3.16)
project(cardputer_civ CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(cz_core STATIC core/civ.cpp core/diplomacy.cpp core/engine.cpp core/ed25519.cpp core/update.cpp core/codes.cpp core/seal.cpp core/attest.cpp)
target_include_directories(cz_core PUBLIC core)
target_compile_options(cz_core PRIVATE -Wall -Wextra)

add_library(cz_radio STATIC radio/serial_port.cpp radio/lora_radio.cpp radio/ble_frag.cpp radio/ble_hci.cpp radio/ble_ad.cpp radio/radio_manager.cpp radio/sx1262.cpp radio/sx1262_linux.cpp radio/gps.cpp)
target_link_libraries(cz_radio PUBLIC cz_core)
target_compile_options(cz_radio PRIVATE -Wall -Wextra)

add_executable(test_radio tests/test_radio.cpp)
target_link_libraries(test_radio cz_radio)

add_executable(test_core tests/test_core.cpp)
target_link_libraries(test_core cz_core)

add_executable(sim_demo tools/sim_demo.cpp)
target_link_libraries(sim_demo cz_core)

add_library(cz_app STATIC app/ui.cpp app/scene.cpp app/tones.cpp app/config.cpp app/platform_linux.cpp app/mirror.cpp)
target_link_libraries(cz_app PUBLIC cz_radio)
target_compile_options(cz_app PRIVATE -Wall -Wextra)

add_executable(civ-zero app/civ_zero.cpp)
target_link_libraries(civ-zero cz_app)

add_executable(test_app tests/test_app.cpp)
target_link_libraries(test_app cz_app)
