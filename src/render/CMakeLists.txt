add_library(render STATIC
	background_task.cpp
	background_task.hpp
	frame_markers.cpp
	frame_markers.hpp
	frame_rate.hpp
	model_renderer.cpp
	model_renderer.hpp
	multisampling.hpp
	outline_renderer.cpp
	outline_renderer.hpp
	particle_renderer.cpp
	particle_renderer.hpp
	renderer.cpp
	renderer.hpp
	shadow_map.cpp
	shadow_map.hpp
	terrain_renderer.cpp
	terrain_renderer.hpp
	texture_upload.cpp
	texture_upload.hpp
)
target_include_directories(render PUBLIC "${PROJECT_SOURCE_DIR}/src")
# as system headers, so that the engine's warnings don't apply to them
target_link_libraries(render PUBLIC formats glm::glm vkte PRIVATE engine_options)
target_compile_definitions(render PRIVATE ENGINE_SHADER_DIR="${CMAKE_CURRENT_BINARY_DIR}/shaders")
compile_shaders(render_shaders "${CMAKE_CURRENT_SOURCE_DIR}/shaders" "${CMAKE_CURRENT_BINARY_DIR}/shaders")
add_dependencies(render render_shaders)
set_target_properties(vkte PROPERTIES SYSTEM ON)
