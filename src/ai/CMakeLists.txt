add_library(ai STATIC
	computer_player.cpp
	computer_player.hpp
)
target_include_directories(ai PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(ai PUBLIC sim PRIVATE engine_options)
