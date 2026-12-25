add_executable(engine
	game_data.cpp
	game_data.hpp
	animator.cpp
	animator.hpp
	battle_effects.cpp
	battle_effects.hpp
	cheat_window.cpp
	cheat_window.hpp
	diplomacy_window.cpp
	diplomacy_window.hpp
	start_menu.cpp
	start_menu.hpp
	statistics_window.cpp
	statistics_window.hpp
	citizen_assignment.cpp
	civilizations.cpp
	civilizations.hpp
	console.cpp
	crash_report.cpp
	crash_report.hpp
	console.hpp
	display.cpp
	display.hpp
	fog_of_war.cpp
	fog_of_war.hpp
	game_setup.cpp
	game_setup.hpp
	installation.cpp
	installation.hpp
	main.cpp
	game_sounds.cpp
	game_sounds.hpp
	game_view.cpp
	game_view.hpp
	hud.cpp
	key_bindings.cpp
	key_bindings.hpp
	hud.hpp
	input_script.cpp
	input_script.hpp
	main_menu.cpp
	main_menu.hpp
	map_assets.cpp
	map_assets.hpp
	match.cpp
	match.hpp
	model_browser.cpp
	model_browser.hpp
	model_source.hpp
	model_viewer.cpp
	model_viewer.hpp
	nif_converter.cpp
	nif_converter.hpp
	second_game.cpp
	second_game.hpp
	second_map_viewer.cpp
	second_map_viewer.hpp
	second_match.cpp
	second_match.hpp
	second_mission.cpp
	second_mission.hpp
	second_mission_view.cpp
	second_mission_view.hpp
	second_pictures.cpp
	second_pictures.hpp
	second_rules.cpp
	second_rules.hpp
	second_terrain.cpp
	second_terrain.hpp
	table_rules.cpp
	table_rules.hpp
	third_rules.cpp
	third_rules.hpp
	third_tables.cpp
	third_tables.hpp
	campaigns.cpp
	campaigns.hpp
	mission.cpp
	mission.hpp
	mission_view.cpp
	mission_screen.cpp
	mission_screen.hpp
	mission_view.hpp
	chat_box.cpp
	chat_box.hpp
	net_game.cpp
	net_game.hpp
	mouse_pointer.cpp
	mouse_pointer.hpp
	music_box.cpp
	music_box.hpp
	options.cpp
	options.hpp
	options_window.cpp
	options_window.hpp
	orbit_camera.cpp
	orbit_camera.hpp
	particle_effects.cpp
	particle_effects.hpp
	power_effects.cpp
	power_effects.hpp
	random_map.cpp
	team_places.cpp
	random_map.hpp
	replay_file.cpp
	replay_file.hpp
	rts_camera.cpp
	rts_camera.hpp
	saved_games.cpp
	saved_games.hpp
	settings.cpp
	settings.hpp
	setup_screen.cpp
	setup_screen.hpp
	sound_player.cpp
	sound_player.hpp
	ui.cpp
	research.cpp
	research.hpp
	unit_stats.cpp
	unit_stats.hpp
	ui.hpp
	updates.cpp
	updates.hpp
	viewer.hpp
)
target_link_libraries(engine PRIVATE render sim script ai music net update engine_options)
set_target_properties(engine PROPERTIES OUTPUT_NAME "${ENGINE_ID}")
configure_file(product.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/include/app/product.hpp" @ONLY)
target_include_directories(engine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/include")
if (WIN32)
	if (ENGINE_ICON)
		set(ENGINE_ICON_RESOURCE "1 ICON \"${ENGINE_ICON}\"")
	endif()
	configure_file(product.rc.in "${CMAKE_CURRENT_BINARY_DIR}/product.rc" @ONLY)
	target_sources(engine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/product.rc")
	# no console window, but still the usual main()
	set_target_properties(engine PROPERTIES WIN32_EXECUTABLE ON)
	if (MSVC)
		target_link_options(engine PRIVATE /ENTRY:mainCRTStartup)
		target_link_libraries(engine PRIVATE dbghelp)
	endif()
endif()
if (MSVC)
	target_sources(engine PRIVATE "${PROJECT_SOURCE_DIR}/src/utf8.manifest")
endif()
if (ENGINE_SANITIZE AND NOT MSVC)
	target_sources(engine PRIVATE sanitizer_support.cpp)
endif()

# vkte is static, but its dependencies may come as DLLs
if (WIN32)
	add_custom_command(
		TARGET engine POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:engine> $<TARGET_FILE_DIR:engine>
		COMMAND_EXPAND_LISTS
	)
endif()
