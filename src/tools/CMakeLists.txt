add_executable(asset_tool
	asset_tool.cpp
)
target_link_libraries(asset_tool PRIVATE formats music engine_options)
if (MSVC)
	target_sources(asset_tool PRIVATE "${PROJECT_SOURCE_DIR}/src/utf8.manifest")
endif()
