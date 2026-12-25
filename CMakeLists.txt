cmake_minimum_required(VERSION 3.25)
# The last part of the version is given by .github/workflows/release.yml, which counts the releases; 0 is a build of one's own.
set(ENGINE_PATCH_VERSION 0 CACHE STRING "The last part of the version")
project(engine VERSION 0.1.${ENGINE_PATCH_VERSION} DESCRIPTION "A modern engine for playing Empire Earth (2001) on current systems" LANGUAGES C CXX)

# The name, the version (above) and the icon of the program and its packages, which nothing else spells out. Within the code, it is
# just the engine.
set(ENGINE_NAME "Epochwright")
# of the executable, the packages and the directory with the user's data; changing it later loses track of existing saved games
set(ENGINE_ID "epochwright")
# made by assets/icon/make_ico.py
set(ENGINE_ICON "${PROJECT_SOURCE_DIR}/assets/icon/epochwright.ico")

# Where installed programs look for updates: the manifest that scripts/make_release.ps1 writes. Everybody has to be able to read it, and
# programs that are already installed only know this address and this key, so neither may change without a release at the old one.
set(ENGINE_UPDATE_URL "https://github.com/Matze64x/Epochwright/releases/latest/download/latest.txt")
file(READ cmake/update_public_key.txt ENGINE_UPDATE_PUBLIC_KEY)
string(STRIP "${ENGINE_UPDATE_PUBLIC_KEY}" ENGINE_UPDATE_PUBLIC_KEY)

file(WRITE "${PROJECT_BINARY_DIR}/version.txt" "${PROJECT_VERSION}\n")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# making a package shouldn't build the parts of the dependencies that nothing uses
set(CMAKE_SKIP_INSTALL_ALL_DEPENDENCY ON)

option(ENGINE_SANITIZE "Build the engine's own code with address and undefined behavior sanitizers" OFF)

find_program(CCACHE_PROGRAM ccache)
if (CCACHE_PROGRAM)
	set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
	set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
endif()

if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
	find_program(MOLD_PROGRAM mold)
	if (MOLD_PROGRAM)
		add_link_options(-fuse-ld=mold)
	endif()
endif()

set(ENABLE_VKTE_LOGGING ON CACHE BOOL "Enable vkte logging")
# cmake/shaders.cmake does it
set(VKTE_SLANG OFF CACHE BOOL "Compile shaders with Slang at runtime instead of loading their SPIR-V" FORCE)
add_subdirectory(dependencies/vkTurboEngine)

include(FetchContent)
FetchContent_Declare(glm
	GIT_REPOSITORY https://github.com/g-truc/glm.git
	GIT_TAG 8d1fd52e5ab5590e2c81768ace50c72bae28f2ed # 1.0.3
	SYSTEM
)
FetchContent_MakeAvailable(glm)
include(cmake/shaders.cmake)

# warnings and sanitizers for the engine's own targets, not for the dependencies
add_library(engine_options INTERFACE)
if (MSVC)
	target_compile_options(engine_options INTERFACE /W4 /permissive- /utf-8)
	# relinking incrementally after a library changed often fails with LNK1235
	target_link_options(engine_options INTERFACE /INCREMENTAL:NO)
	# The names of functions for crash reports, in a file of their own that isn't part of the packages. ccache can't work with /Zi.
	target_compile_options(engine_options INTERFACE $<$<CONFIG:Release>:/Z7>)
	target_link_options(engine_options INTERFACE $<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF> $<$<CONFIG:Release>:/PDBALTPATH:%_PDB%>)
else()
	target_compile_options(engine_options INTERFACE -Wall -Wextra -Wpedantic -Wconversion)
	# constructor parameters may be named like the members they initialize, which only GCC would warn about
	target_compile_options(engine_options INTERFACE $<IF:$<CXX_COMPILER_ID:GNU>,-Wshadow=local,-Wshadow>)
	if (ENGINE_SANITIZE)
		target_compile_options(engine_options INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
		target_link_options(engine_options INTERFACE -fsanitize=address,undefined)
	endif()
endif()

add_subdirectory(src/formats)
add_subdirectory(src/script)
add_subdirectory(src/sim)
add_subdirectory(src/ai)
add_subdirectory(src/music)
add_subdirectory(src/net)
add_subdirectory(src/update)
add_subdirectory(src/render)
add_subdirectory(src/app)
add_subdirectory(src/tools)
include(cmake/packaging.cmake)

option(ENGINE_TESTS "Build the tests" ON)
if (ENGINE_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()
