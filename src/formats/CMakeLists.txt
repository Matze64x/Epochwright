include(FetchContent)
# a single header that decodes JPEG files; it has no build of its own
FetchContent_Declare(stb
	GIT_REPOSITORY https://github.com/nothings/stb.git
	GIT_TAG 21866938dc8288aec83f31bb02e655a0d3847cd7
	SOURCE_SUBDIR does_not_exist
	SYSTEM
)
FetchContent_MakeAvailable(stb)
set(stb_SOURCE_DIR "${stb_SOURCE_DIR}" PARENT_SCOPE)

add_library(formats STATIC
	byte_reader.cpp
	byte_reader.hpp
	area_effect_table.cpp
	area_effect_table.hpp
	calamity_table.cpp
	calamity_table.hpp
	button_table.cpp
	button_table.hpp
	cem.cpp
	cem.hpp
	civilization_tables.cpp
	civilization_tables.hpp
	color_table.cpp
	color_table.hpp
	damage_tables.cpp
	damage_tables.hpp
	dcl.cpp
	dcl.hpp
	effect_tables.cpp
	effect_tables.hpp
	error.hpp
	fixed_records.cpp
	fixed_records.hpp
	dls.cpp
	dls.hpp
	game_version.hpp
	graphics_table.cpp
	graphics_table.hpp
	jpeg.cpp
	jpeg.hpp
	music.cpp
	music.hpp
	object_table.cpp
	object_table.hpp
	packed_block.cpp
	packed_block.hpp
	riff.cpp
	riff.hpp
	scenario.cpp
	scenario.hpp
	scenario_script.cpp
	scenario_script.hpp
	sound_table.cpp
	sound_table.hpp
	ssa.cpp
	ssa.hpp
	sst.cpp
	sst.hpp
	string_table.cpp
	string_table.hpp
	tech_tree.cpp
	tech_tree.hpp
	upgrade_table.cpp
	upgrade_table.hpp
	terrain_table.cpp
	texture_path.cpp
	texture_path.hpp
	terrain_table.hpp
)
target_include_directories(formats PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_include_directories(formats SYSTEM PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(formats PRIVATE engine_options)
