add_library(music STATIC
	piece.cpp
	piece.hpp
	player.cpp
	player.hpp
	reverb.cpp
	reverb.hpp
	synthesizer.cpp
	synthesizer.hpp
)
target_include_directories(music PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(music PUBLIC formats PRIVATE engine_options)
