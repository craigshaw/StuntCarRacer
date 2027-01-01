# CTest runs already-built executables. It never builds or imports private media.
set(SCR_TEST_ASSET_PACK "${PROJECT_SOURCE_DIR}/analysis/assets/stunt-car-racer.scr-assets"
  CACHE FILEPATH "Local asset pack for native integration tests")
set(SCR_TEST_ADF "${PROJECT_SOURCE_DIR}/Stunt Car Racer (MicroStyle).adf"
  CACHE FILEPATH "Optional local ADF for launcher import tests")
set(SCR_TEST_PAYLOAD "${PROJECT_SOURCE_DIR}/analysis/reference/vesuri/offline-extracted-payload.bin"
  CACHE FILEPATH "Local original payload for test-only comparisons")
set(SCR_TEST_CAPTURE "${PROJECT_SOURCE_DIR}/analysis/captures/race/chip-000000.bin"
  CACHE FILEPATH "Local captured sample state for audio integration tests")
set(SCR_TEST_ALTERNATE_ASSET_PACK "${PROJECT_SOURCE_DIR}/analysis/assets/stunt-car-racer-woodpecker.scr-assets"
  CACHE FILEPATH "Optional second verified ADF pack for cross-disk tests")
set(SCR_TEST_GHOST_REFERENCE "${PROJECT_SOURCE_DIR}/analysis/native-cockpit/captured-three-lap-race/original.csv"
  CACHE FILEPATH "Optional retained original trace for the static ghost proof")
set(test_output "${PROJECT_BINARY_DIR}/test-output/$<CONFIG>")

if(TARGET native_ghost_proof)
  add_test(NAME native_ghost_proof COMMAND "${CMAKE_COMMAND}"
    "-DPROOF_EXECUTABLE=$<TARGET_FILE:native_ghost_proof>"
    "-DPROOF_CHIP=${SCR_TEST_CAPTURE}" "-DPROOF_PAYLOAD=${SCR_TEST_PAYLOAD}"
    "-DPROOF_INPUTS=${PROJECT_SOURCE_DIR}/tests/replays/laps/authored-lap-506.csv"
    "-DPROOF_REFERENCE=${SCR_TEST_GHOST_REFERENCE}"
    "-DPROOF_OUTPUT=${test_output}/native_ghost_proof"
    -P "${PROJECT_SOURCE_DIR}/cmake/RunGhostProof.cmake")
  set_tests_properties(native_ghost_proof PROPERTIES LABELS "native;assets;capture"
    TIMEOUT 180 SKIP_REGULAR_EXPRESSION "SKIP: missing local ghost proof input")
endif()

function(scr_test target label input)
  add_test(NAME ${target} COMMAND "${CMAKE_COMMAND}"
    "-DTEST_EXECUTABLE=$<TARGET_FILE:${target}>"
    "-DTEST_INPUT=${input}"
    "-DTEST_ARGUMENTS=${ARGN}"
    "-DTEST_OUTPUT=${test_output}/${target}"
    "-DTEST_BUILD_ROOT=${PROJECT_BINARY_DIR}"
    "-DTEST_ADF=${SCR_TEST_ADF}"
    "-DTEST_PAYLOAD=${SCR_TEST_PAYLOAD}"
    -P "${PROJECT_SOURCE_DIR}/cmake/RunNativeTest.cmake")
  set_tests_properties(${target} PROPERTIES
    LABELS "${label}" TIMEOUT 600 SKIP_REGULAR_EXPRESSION "SKIP: missing local test input")
endfunction()

if(TARGET native_ghost_bridge_proof)
  scr_test(native_ghost_bridge_proof "native;assets" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_ghost_bridge_proof")
endif()

if(TARGET native_timing_proof)
  set(timing_capture_arguments)
  if(EXISTS "${SCR_TEST_CAPTURE}")
    list(APPEND timing_capture_arguments "${SCR_TEST_CAPTURE}"
      "${PROJECT_SOURCE_DIR}/tests/replays/laps/authored-race-1463.csv")
  endif()
  scr_test(native_timing_proof "native;assets;timing" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_timing_proof" ${timing_capture_arguments})
endif()

foreach(target enhanced_records_tests crossing_estimation_tests lap_timing_tests hall_of_fame_tests hall_table_codec_tests hall_browser_tests hall_ghost_codec_tests paula_mixer_tests presentation_interpolation_tests drive_input_tests ghost_car_tests ghost_bridge_tests lap_recording_tests ghost_lap_codec_tests)
  scr_test(${target} "native;unit" "")
endforeach()
scr_test(player_data_layout_tests "native;unit;storage" "" "${test_output}/player_data_layout_tests")
scr_test(frame_timing_tests "native;unit;timing" "")
scr_test(software_renderer_tests "native;assets" "${SCR_TEST_PAYLOAD}" "${SCR_TEST_PAYLOAD}")

if(WIN32)
  set(linked_inputs "${PROJECT_SOURCE_DIR}/tests/replays/link/little-ramp.csv")
  scr_test(native_split_screen_tests "native;assets" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_split_screen_tests" "${linked_inputs}"
    "${PROJECT_SOURCE_DIR}/tests/replays/link/wreck.csv")
  set(linked_alternate "")
  if(EXISTS "${SCR_TEST_ALTERNATE_ASSET_PACK}")
    set(linked_alternate "${SCR_TEST_ALTERNATE_ASSET_PACK}")
  endif()
  scr_test(native_linked_race_tests "native;assets" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${linked_inputs}" ${linked_alternate})
  scr_test(native_lan_setup_tests "native;assets;lan" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_lan_setup_tests" ${linked_alternate})
  scr_test(native_lan_player_tests "native;assets;lan;ui" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_lan_player_tests" ${linked_alternate})
  set_tests_properties(native_lan_player_tests PROPERTIES RUN_SERIAL TRUE TIMEOUT 90)
  scr_test(little_ramp_draft_tests "native;assets;timing" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${PROJECT_SOURCE_DIR}/tools/replay/tracks/little-ramp-raised.txt"
    "${PROJECT_SOURCE_DIR}/tests/replays/laps/little-ramp-raised.csv" "${test_output}/little_ramp_draft_tests")
  scr_test(native_multiplayer_store_tests "native;unit;storage" "" "${test_output}/native_multiplayer_store_tests")
  set_tests_properties(native_multiplayer_store_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(native_multiplayer_saved_session_tests "native;assets;storage;ui" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_multiplayer_saved_session_tests")
  set_tests_properties(native_multiplayer_saved_session_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(native_multiplayer_checkpoint_tests "native;unit;storage" "")
  scr_test(native_multiplayer_checkpoint_session_tests "native;assets;storage" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_multiplayer_checkpoint_session_tests")
  set_tests_properties(native_multiplayer_checkpoint_session_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(career_folder_tests "native;unit;storage" "" "${test_output}/career_folder_tests")
  scr_test(native_career_folder_session_tests "native;assets;storage;ui" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_career_folder_session_tests")
  set_tests_properties(native_career_folder_session_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(player_data_ownership_tests "native;unit;storage" "" "${test_output}/player_data_ownership_tests" "$<TARGET_FILE:native_game>")
  set_tests_properties(player_data_ownership_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(native_enhanced_ui_tests "native;assets;capture;ui" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_enhanced_ui_tests" "${SCR_TEST_CAPTURE}" "${SCR_TEST_PAYLOAD}" "${PROJECT_SOURCE_DIR}/tests/replays/laps/authored-race-1463.csv")
  set_tests_properties(native_enhanced_ui_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(enhanced_clock_tests "native;unit" "")
  scr_test(native_enhanced_session_tests "native;assets;capture;storage" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_enhanced_session_tests"
    "${SCR_TEST_CAPTURE}" "${SCR_TEST_PAYLOAD}" "${PROJECT_SOURCE_DIR}/tests/replays/laps/authored-race-1463.csv")
  set_tests_properties(native_enhanced_session_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(enhanced_capture_tests "native;unit" "")
  scr_test(enhanced_store_tests "native;unit;storage" "" "${test_output}/enhanced_store_tests")
  set_tests_properties(enhanced_store_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(native_lap_timing_tests "native;assets;timing" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_lap_timing_tests"
    "${SCR_TEST_CAPTURE}" "${SCR_TEST_PAYLOAD}" "${PROJECT_SOURCE_DIR}/tests/replays/laps/authored-race-1463.csv")
  scr_test(native_hall_challenge_tests "native;assets;capture" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_hall_challenge_tests" "${SCR_TEST_CAPTURE}" "${SCR_TEST_PAYLOAD}"
    "${PROJECT_SOURCE_DIR}/tests/replays/laps/authored-race-1463.csv")
  set_tests_properties(native_hall_challenge_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(native_hall_browser_tests "native;assets" "${SCR_TEST_ASSET_PACK}" "${SCR_TEST_ASSET_PACK}" "${test_output}/native_hall_browser_tests")
  set_tests_properties(native_hall_browser_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(native_hall_completion_tests "native;assets;capture" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_hall_completion_tests" "${SCR_TEST_CAPTURE}" "${SCR_TEST_PAYLOAD}"
    "${PROJECT_SOURCE_DIR}/tests/replays/laps/authored-race-1463.csv")
  set_tests_properties(native_hall_completion_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(hall_completion_tests "native;unit" "")
  scr_test(shared_hall_store_tests "native;unit" "" "${test_output}/shared_hall_store_tests")
  set_tests_properties(shared_hall_store_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(shared_hall_storage_tests "native;unit" "" "${test_output}/shared_hall_storage_tests")
  set_tests_properties(shared_hall_storage_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(native_practice_ghost_tests "native;assets;capture" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_practice_ghost_tests" "${SCR_TEST_CAPTURE}" "${SCR_TEST_PAYLOAD}"
    "${PROJECT_SOURCE_DIR}/tests/replays/laps/authored-race-1463.csv" "${SCR_TEST_GHOST_REFERENCE}")
  set_tests_properties(native_practice_ghost_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(native_ghost_store_tests "native;unit" "" "${test_output}/native_ghost_store_tests")
  set_tests_properties(native_ghost_store_tests PROPERTIES RUN_SERIAL TRUE)
  scr_test(native_lap_recording_tests "native;assets" "${SCR_TEST_ASSET_PACK}"
    "${SCR_TEST_ASSET_PACK}" "${test_output}/native_lap_recording_tests"
    "${SCR_TEST_CAPTURE}" "${SCR_TEST_PAYLOAD}"
    "${PROJECT_SOURCE_DIR}/tests/replays/laps/authored-race-1463.csv" "${SCR_TEST_GHOST_REFERENCE}")
  scr_test(native_audio_tests "native;assets;capture" "${SCR_TEST_CAPTURE}" "${SCR_TEST_CAPTURE}")
  scr_test(native_effects_interpolation_tests "native;unit" "")
  scr_test(native_save_store_tests "native;unit" "" "${test_output}/native_save_store_tests")
  foreach(target native_game_session_tests native_opening_session_tests native_startup_tests native_single_race_tests
      draw_bridge_driving_tests native_opponent_driving_tests native_opponent_session_tests
      native_multiplayer_session_tests native_career_session_tests native_save_session_tests
      native_display_tests native_launcher_tests native_navigation_tests native_autosave_tests native_extended_view_tests native_lap_timer_tests native_track_visibility_tests)
    set(alternate_pack)
    if(target STREQUAL "native_autosave_tests" AND EXISTS "${SCR_TEST_ALTERNATE_ASSET_PACK}")
      list(APPEND alternate_pack "${SCR_TEST_ALTERNATE_ASSET_PACK}")
    endif()
    scr_test(${target} "native;assets" "${SCR_TEST_ASSET_PACK}"
      "${SCR_TEST_ASSET_PACK}" "${test_output}/${target}" ${alternate_pack})
  endforeach()
  # These suites create native windows. Serialize their use of the desktop.
  set_tests_properties(native_display_tests native_launcher_tests PROPERTIES
    RESOURCE_LOCK windows_ui LABELS "native;assets;ui")
  # Match the existing wrappers' host checks: atomic replacement/read-only-file
  # exercises and native windows run without competing test processes.
  set_tests_properties(native_save_store_tests native_save_session_tests
    native_display_tests native_launcher_tests PROPERTIES RUN_SERIAL TRUE)
endif()

if(SCR_BUILD_ORACLE)
  foreach(target track_initialization_oracle draw_bridge_oracle
      native_menu_render_tests native_menu_flow_tests native_palette_fade_tests)
    scr_test(${target} "oracle;assets" "${SCR_TEST_PAYLOAD}" "${SCR_TEST_PAYLOAD}")
  endforeach()
  if(WIN32)
    scr_test(computer_link_oracle "oracle;assets" "${SCR_TEST_PAYLOAD}"
      "${SCR_TEST_PAYLOAD}" "${linked_inputs}" "${PROJECT_SOURCE_DIR}/tests/replays/link/wreck.csv")
    foreach(stage native_opening_flow native_player_name native_opening_render
        native_hall_of_fame native_hall_records native_save_state native_save_menu
        native_multiplayer_state native_multiplayer_render native_opponent_race
        native_competition_render native_career_state)
      scr_test(${stage}_tests "oracle;assets" "${SCR_TEST_PAYLOAD}" "${SCR_TEST_PAYLOAD}")
    endforeach()
    foreach(target native_track_preview_tests scene_commands_tests)
      scr_test(${target} "oracle;assets" "${SCR_TEST_ASSET_PACK}" "${SCR_TEST_ASSET_PACK}")
    endforeach()
    scr_test(native_render_audit "oracle;assets" "${SCR_TEST_ASSET_PACK}"
      "${SCR_TEST_ASSET_PACK}" "${test_output}/native_render_audit")
  endif()
endif()

# Python is a verification tool, never a dependency of the player executable.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  if(TARGET native_lan)
    add_test(NAME native_lan_session_tests COMMAND "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/integration/lan_session.py" --host "$<TARGET_FILE:native_lan>"
      --pack "${SCR_TEST_ASSET_PACK}" --alternate "${SCR_TEST_ALTERNATE_ASSET_PACK}")
    set_tests_properties(native_lan_session_tests PROPERTIES LABELS "native;assets;lan" SKIP_RETURN_CODE 77 TIMEOUT 120)
  endif()
  if(TARGET native_linked_peer)
    add_test(NAME native_linked_sync_tests COMMAND "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/scripts/check_linked_sync.py"
      --peer "$<TARGET_FILE:native_linked_peer>" --pack "${SCR_TEST_ASSET_PACK}"
      --alternate "${SCR_TEST_ALTERNATE_ASSET_PACK}" --output "${test_output}/native_linked_sync_tests")
    set_tests_properties(native_linked_sync_tests PROPERTIES LABELS "native;assets" SKIP_RETURN_CODE 77 TIMEOUT 600)
    add_test(NAME native_lan_sync_tests COMMAND "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/scripts/check_linked_sync.py" --lan
      --peer "$<TARGET_FILE:native_linked_peer>" --pack "${SCR_TEST_ASSET_PACK}"
      --alternate "${SCR_TEST_ALTERNATE_ASSET_PACK}" --output "${test_output}/native_lan_sync_tests")
    set_tests_properties(native_lan_sync_tests PROPERTIES LABELS "native;assets;lan" SKIP_RETURN_CODE 77 TIMEOUT 600)
  endif()
  if(WIN32)
    add_test(NAME recomplauncher_setup_tests COMMAND "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/integration/recomplauncher_setup.py" "$<TARGET_FILE:native_game>" "${SCR_TEST_ADF}")
    set_tests_properties(recomplauncher_setup_tests PROPERTIES LABELS "native;assets;storage"
      ENVIRONMENT "SCR_TEST_OUTPUT_ROOT=${test_output}/python" SKIP_RETURN_CODE 77 TIMEOUT 60)
  endif()
  if(WIN32 AND TARGET native_replay_viewer)
    add_test(NAME little_ramp_editor_ui COMMAND "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/integration/little_ramp_editor_ui.py" "$<TARGET_FILE:native_replay_viewer>"
      "${SCR_TEST_ASSET_PACK}" "${test_output}/little_ramp_editor_ui")
    set_tests_properties(little_ramp_editor_ui PROPERTIES LABELS "native;assets;ui" SKIP_RETURN_CODE 77 TIMEOUT 45)
  endif()
  add_test(NAME repository_asset_policy COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/scripts/check_repository_assets.py" --worktree)
  foreach(suite asset_policy driving_replay_wrapper game_check_output replay_lap release_policy)
    add_test(NAME ${suite}_tests COMMAND "${Python3_EXECUTABLE}"
      -m unittest discover -s tests/unit -p test_${suite}.py)
    set_tests_properties(${suite}_tests PROPERTIES
      ENVIRONMENT "SCR_TEST_OUTPUT_ROOT=${test_output}/python")
  endforeach()
  set_tests_properties(repository_asset_policy asset_policy_tests driving_replay_wrapper_tests game_check_output_tests replay_lap_tests release_policy_tests PROPERTIES
    LABELS "source" WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" TIMEOUT 120)
else()
  message(STATUS "Python3 not found: source-policy CTests are unavailable")
endif()
