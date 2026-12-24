add_library(script STATIC
	campaign_mission.cpp
	campaign_mission.hpp
	functions.hpp
	machine.cpp
	machine.hpp
	program.cpp
	program.hpp
)
target_include_directories(script PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(script PUBLIC formats sim PRIVATE engine_options)
