add_library(formats STATIC
	byte_reader.cpp
	byte_reader.hpp
	button_table.cpp
	button_table.hpp
	cem.cpp
	cem.hpp
	color_table.cpp
	color_table.hpp
	damage_tables.cpp
	damage_tables.hpp
	dcl.cpp
	dcl.hpp
	error.hpp
	fixed_records.cpp
	fixed_records.hpp
	graphics_table.cpp
	graphics_table.hpp
	object_table.cpp
	object_table.hpp
	packed_block.cpp
	packed_block.hpp
	scenario.cpp
	scenario.hpp
	ssa.cpp
	ssa.hpp
	sst.cpp
	sst.hpp
	string_table.cpp
	string_table.hpp
	tech_tree.cpp
	tech_tree.hpp
	terrain_table.cpp
	terrain_table.hpp
)
target_include_directories(formats PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(formats PRIVATE engine_options)
