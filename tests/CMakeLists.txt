include(FetchContent)
FetchContent_Declare(Catch2
	GIT_REPOSITORY https://github.com/catchorg/Catch2.git
	GIT_TAG 5010924c4d8e912e64fd64a11819eecacf572c06 # v3.16.1
	SYSTEM
)
FetchContent_MakeAvailable(Catch2)
list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
include(Catch)

add_executable(formats_tests
	formats/byte_writer.cpp
	formats/byte_writer.hpp
	formats/button_table_tests.cpp
	formats/cem_tests.cpp
	formats/civilization_tables_tests.cpp
	formats/color_table_tests.cpp
	formats/damage_tables_tests.cpp
	formats/dcl_tests.cpp
	formats/ddf_tests.cpp
	formats/xml_tests.cpp
	formats/effect_table_tests.cpp
	formats/effect_tables_tests.cpp
	formats/graphics_table_tests.cpp
	formats/inflate_tests.cpp
	formats/jpeg_tests.cpp
	formats/implode.cpp
	formats/implode.hpp
	formats/library_image_tests.cpp
	formats/music_files.cpp
	formats/music_files.hpp
	formats/music_tests.cpp
	formats/nif_tests.cpp
	formats/object_table_tests.cpp
	formats/scenario_script_tests.cpp
	formats/scenario_tests.cpp
	formats/second_map_tests.cpp
	formats/sound_table_tests.cpp
	formats/ssa_tests.cpp
	formats/sst_tests.cpp
	formats/string_table_tests.cpp
	formats/table_helpers.cpp
	formats/table_helpers.hpp
	formats/tech_tree_tests.cpp
	formats/temporary_file.cpp
	formats/temporary_file.hpp
	formats/terrain_table_tests.cpp
	formats/zip_tests.cpp
)
target_include_directories(formats_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(formats_tests PRIVATE formats engine_options Catch2::Catch2WithMain)
catch_discover_tests(formats_tests)

add_executable(sim_tests
	sim/civilization_tests.cpp
	sim/combat_tests.cpp
	sim/crown_tests.cpp
	sim/economy_tests.cpp
	sim/effect_tests.cpp
	sim/fixed_tests.cpp
	sim/flight_tests.cpp
	sim/gate_tests.cpp
	sim/mission_tests.cpp
	sim/nav_grid_tests.cpp
	sim/order_tests.cpp
	sim/power_tests.cpp
	sim/replay_tests.cpp
	sim/road_tests.cpp
	sim/script_tests.cpp
	sim/skill_tests.cpp
	sim/territory_tests.cpp
	sim/trade_tests.cpp
	sim/transport_tests.cpp
	sim/upgrade_tests.cpp
	sim/test_map.cpp
	sim/test_map.hpp
	sim/way_tests.cpp
	sim/world_tests.cpp
)
target_include_directories(sim_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(sim_tests PRIVATE sim engine_options Catch2::Catch2WithMain)
catch_discover_tests(sim_tests)

add_executable(music_tests
	formats/byte_writer.cpp
	formats/byte_writer.hpp
	formats/music_files.cpp
	formats/music_files.hpp
	music/player_tests.cpp
)
target_include_directories(music_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(music_tests PRIVATE music engine_options Catch2::Catch2WithMain)
catch_discover_tests(music_tests)

add_executable(ai_tests
	ai/computer_player_tests.cpp
)
target_link_libraries(ai_tests PRIVATE ai engine_options Catch2::Catch2WithMain)
catch_discover_tests(ai_tests)

add_executable(update_tests
	update/manifest_tests.cpp
)
target_link_libraries(update_tests PRIVATE update engine_options Catch2::Catch2WithMain)
catch_discover_tests(update_tests)

add_executable(net_tests
	net/net_tests.cpp
)
target_link_libraries(net_tests PRIVATE net engine_options Catch2::Catch2WithMain)
catch_discover_tests(net_tests)

add_executable(script_tests
	script/machine_tests.cpp
)
target_link_libraries(script_tests PRIVATE script engine_options Catch2::Catch2WithMain)
catch_discover_tests(script_tests)
