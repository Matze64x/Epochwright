add_executable(engine
	main.cpp
	options.cpp
	options.hpp
)
target_link_libraries(engine PRIVATE render engine_options)
if (ENGINE_SANITIZE AND NOT MSVC)
	target_sources(engine PRIVATE leak_suppressions.cpp)
endif()

# vkte is static, but its dependencies may come as DLLs
if (WIN32)
	add_custom_command(
		TARGET engine POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:engine> $<TARGET_FILE_DIR:engine>
		COMMAND_EXPAND_LISTS
	)
endif()
