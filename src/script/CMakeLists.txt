add_library(script STATIC
	functions.hpp
	machine.cpp
	machine.hpp
	program.cpp
	program.hpp
)
target_include_directories(script PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(script PUBLIC formats PRIVATE engine_options)
