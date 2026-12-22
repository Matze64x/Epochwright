add_library(render STATIC
	renderer.cpp
	renderer.hpp
)
target_include_directories(render PUBLIC "${PROJECT_SOURCE_DIR}/src")
# as system headers, so that the engine's warnings don't apply to them
target_link_libraries(render PUBLIC vkte PRIVATE engine_options)
set_target_properties(vkte PROPERTIES SYSTEM ON)
