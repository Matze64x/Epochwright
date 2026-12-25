add_executable(asset_tool
	asset_tool.cpp
)
target_link_libraries(asset_tool PRIVATE formats music engine_options)
if (MSVC)
	target_sources(asset_tool PRIVATE "${PROJECT_SOURCE_DIR}/src/utf8.manifest")
	add_executable(crash_reader crash_reader.cpp)
	target_link_libraries(crash_reader PRIVATE dbghelp engine_options)
	target_sources(crash_reader PRIVATE "${PROJECT_SOURCE_DIR}/src/utf8.manifest")
	# the presets name what they build, which has to exist everywhere
	add_dependencies(asset_tool crash_reader)
endif()
