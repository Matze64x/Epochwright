add_executable(engine
	game_data.cpp
	game_data.hpp
	animator.cpp
	animator.hpp
	battle_effects.cpp
	battle_effects.hpp
	cheat_window.cpp
	cheat_window.hpp
	civilizations.cpp
	civilizations.hpp
	console.cpp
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
	model_viewer.cpp
	model_viewer.hpp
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
	random_map.cpp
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
target_link_libraries(engine PRIVATE render sim ai music update engine_options)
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
	endif()
endif()
if (MSVC)
	target_sources(engine PRIVATE "${PROJECT_SOURCE_DIR}/src/utf8.manifest")
endif()
if (ENGINE_SANITIZE AND NOT MSVC)
	target_sources(engine PRIVATE sanitizer_support.cpp)
	target_compile_definitions(engine PRIVATE ENGINE_SLANG_OPTIMIZER_PATH="$<TARGET_FILE:slang-glslang>")
	target_link_libraries(engine PRIVATE ${CMAKE_DL_LIBS})
	# a loaded library is only found by name if it carries one, which CMake leaves out for this kind
	target_link_options(slang-glslang PRIVATE LINKER:-soname,$<TARGET_FILE_NAME:slang-glslang>)
endif()

# vkte is static, but its dependencies may come as DLLs; Slang loads slang-glslang at runtime, so it is not among them
if (WIN32)
	add_custom_command(
		TARGET engine POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:engine> $<TARGET_FILE:slang-glslang> $<TARGET_FILE_DIR:engine>
		COMMAND_EXPAND_LISTS
	)
endif()
