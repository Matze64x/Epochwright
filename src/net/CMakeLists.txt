add_library(net STATIC
	client.cpp
	client.hpp
	connection.cpp
	connection.hpp
	host.cpp
	host.hpp
	message.cpp
	message.hpp
	pacer.cpp
	pacer.hpp
)
target_include_directories(net PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(net PUBLIC sim PRIVATE engine_options)
if (WIN32)
	target_link_libraries(net PRIVATE ws2_32 iphlpapi)
else()
	find_package(Threads REQUIRED)
	target_link_libraries(net PRIVATE Threads::Threads)
endif()
