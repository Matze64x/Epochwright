add_library(formats STATIC
	byte_reader.cpp
	byte_reader.hpp
	cem.cpp
	cem.hpp
	dcl.cpp
	dcl.hpp
	error.hpp
	graphics_table.cpp
	graphics_table.hpp
	object_table.cpp
	object_table.hpp
	ssa.cpp
	ssa.hpp
	sst.cpp
	sst.hpp
)
target_include_directories(formats PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(formats PRIVATE engine_options)
