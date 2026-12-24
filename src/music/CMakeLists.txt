include(FetchContent)
# a single header that decodes MP3 files; it has no build of its own that is needed
FetchContent_Declare(dr_libs
	GIT_REPOSITORY https://github.com/mackron/dr_libs.git
	GIT_TAG aec2dd20667f54acfdb66031217df6d240f56c52 # dr_mp3 0.7.4
	SOURCE_SUBDIR does_not_exist
	SYSTEM
)
FetchContent_MakeAvailable(dr_libs)
set(dr_libs_SOURCE_DIR "${dr_libs_SOURCE_DIR}" PARENT_SCOPE)

add_library(music STATIC
	piece.cpp
	piece.hpp
	player.cpp
	player.hpp
	recording.cpp
	recording.hpp
	reverb.cpp
	reverb.hpp
	synthesizer.cpp
	synthesizer.hpp
	vorbis.cpp
)
target_include_directories(music PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_include_directories(music SYSTEM PRIVATE "${dr_libs_SOURCE_DIR}" "${stb_SOURCE_DIR}")
target_link_libraries(music PUBLIC formats PRIVATE engine_options)
