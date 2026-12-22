add_library(update STATIC
	manifest.cpp
	manifest.hpp
	system.hpp
	updater.cpp
	updater.hpp
)
if (WIN32)
	target_sources(update PRIVATE system_windows.cpp)
	target_link_libraries(update PRIVATE winhttp bcrypt)
else()
	target_sources(update PRIVATE system_other.cpp)
endif()
target_include_directories(update PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(update PRIVATE engine_options)
