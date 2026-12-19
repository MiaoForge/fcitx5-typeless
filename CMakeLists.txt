# SPDX-License-Identifier: GPL-3.0-only
cmake_minimum_required(VERSION 3.20)
project(fcitx5-typeless VERSION 0.1.0 LANGUAGES CXX)
include(GNUInstallDirs)
include(CTest)
find_package(Fcitx5Core CONFIG REQUIRED)
find_package(json-c CONFIG REQUIRED)

function(voice_module target)
    add_library(${target} MODULE src/voice.cpp)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_link_libraries(${target} PRIVATE Fcitx5::Core json-c::json-c)
    target_link_options(${target} PRIVATE -Wl,-z,defs,-z,relro,-z,now)
    set_target_properties(${target} PROPERTIES PREFIX "")
endfunction()

voice_module(typeless-voice)
install(TARGETS typeless-voice LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/fcitx5)
install(FILES data/TypelessVoiceIME.conf DESTINATION ${CMAKE_INSTALL_DATADIR}/fcitx5/addon)
install(FILES data/typeless-voice.conf DESTINATION ${CMAKE_INSTALL_DATADIR}/fcitx5/inputmethod)

if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    file(REAL_PATH "${Python3_EXECUTABLE}" test_peer)
    # Only the test module accepts Python. It has no install rule.
    voice_module(test-voice)
    target_compile_definitions(test-voice PRIVATE TEST_PEER="${test_peer}")
    foreach(target IN ITEMS test-voice typeless-voice)
        add_test(NAME ${target} COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/session.sh"
                 "$<TARGET_FILE:${target}>" "${Python3_EXECUTABLE}" "${target}")
        set_tests_properties(${target} PROPERTIES TIMEOUT 20)
    endforeach()
endif()
