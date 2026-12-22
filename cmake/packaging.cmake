# What an installed program consists of, and the packages made of it: "cmake --workflow --preset package". On Windows, that is a zip
# and, if Inno Setup's compiler is found, an installer.
#
# Everything is in one directory: the program, its libraries, and what it reads in "shaders" and "licenses".

set(ENGINE_COMPONENT engine)

# next to the program instead of in the system
set_target_properties(engine PROPERTIES INSTALL_RPATH "$ORIGIN")
# Slang loads slang-glslang at runtime
install(TARGETS engine SDL3-shared slang slang-glslang
	RUNTIME DESTINATION . COMPONENT ${ENGINE_COMPONENT}
	LIBRARY DESTINATION . COMPONENT ${ENGINE_COMPONENT} NAMELINK_SKIP
	ARCHIVE DESTINATION lib COMPONENT engine_development EXCLUDE_FROM_ALL
)

if (MSVC)
	set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP ON)
	include(InstallRequiredSystemLibraries)
	install(PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION . COMPONENT ${ENGINE_COMPONENT})
endif()

set(VKTE_DIR "${PROJECT_SOURCE_DIR}/dependencies/vkTurboEngine")
install(DIRECTORY "${PROJECT_SOURCE_DIR}/src/render/shaders/" DESTINATION shaders COMPONENT ${ENGINE_COMPONENT} FILES_MATCHING PATTERN "*.slang")
install(DIRECTORY "${VKTE_DIR}/shaders/vkte/" DESTINATION shaders/vkte COMPONENT ${ENGINE_COMPONENT} FILES_MATCHING PATTERN "*.slang")

# of everything that is part of the program or its libraries
function(install_license name file)
	install(FILES "${file}" DESTINATION licenses RENAME "${name}.txt" COMPONENT ${ENGINE_COMPONENT})
endfunction()
set(SLANG_EXTERNAL_DIR "${VKTE_DIR}/dependencies/slang/external")
install_license(SDL "${VKTE_DIR}/dependencies/SDL3/LICENSE.txt")
install_license("Dear ImGui" "${VKTE_DIR}/dependencies/imgui/LICENSE.txt")
install_license(spdlog "${VKTE_DIR}/dependencies/spdlog/LICENSE")
install_license(fmt "${VKTE_DIR}/dependencies/spdlog/include/spdlog/fmt/bundled/fmt.license.rst")
install_license("Vulkan Memory Allocator" "${VKTE_DIR}/dependencies/VulkanMemoryAllocator/LICENSE.txt")
install_license("Vulkan Headers" "${VKTE_DIR}/dependencies/Vulkan_Headers/LICENSE.md")
install_license("Vulkan Headers (Apache 2.0)" "${VKTE_DIR}/dependencies/Vulkan_Headers/LICENSES/Apache-2.0.txt")
install_license("Vulkan Headers (MIT)" "${VKTE_DIR}/dependencies/Vulkan_Headers/LICENSES/MIT.txt")
install_license(GLM "${glm_SOURCE_DIR}/copying.txt")
install_license(dr_libs "${dr_libs_SOURCE_DIR}/LICENSE")
install_license(Slang "${VKTE_DIR}/dependencies/slang/LICENSE")
install_license(cmark-gfm "${SLANG_EXTERNAL_DIR}/cmark/COPYING")
install_license(glslang "${SLANG_EXTERNAL_DIR}/glslang/LICENSE.txt")
install_license("SPIRV-Headers" "${SLANG_EXTERNAL_DIR}/spirv-headers/LICENSE")
install_license("SPIRV-Tools" "${SLANG_EXTERNAL_DIR}/spirv-tools/LICENSE")
install_license(LZ4 "${SLANG_EXTERNAL_DIR}/lz4/LICENSE")
install_license(miniz "${SLANG_EXTERNAL_DIR}/miniz/LICENSE")
install_license(unordered_dense "${SLANG_EXTERNAL_DIR}/unordered_dense/LICENSE")

configure_file("${CMAKE_CURRENT_LIST_DIR}/readme.txt.in" "${PROJECT_BINARY_DIR}/package/readme.txt" @ONLY NEWLINE_STYLE WIN32)
install(FILES "${PROJECT_BINARY_DIR}/package/readme.txt" DESTINATION . COMPONENT ${ENGINE_COMPONENT})

set(CPACK_PACKAGE_NAME "${ENGINE_NAME}")
set(CPACK_PACKAGE_VENDOR "${ENGINE_NAME}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "${ENGINE_NAME}")
set(CPACK_PACKAGE_EXECUTABLES "${ENGINE_ID};${ENGINE_NAME}")
set(CPACK_PACKAGE_DIRECTORY "${PROJECT_BINARY_DIR}/package")
set(CPACK_VERBATIM_VARIABLES ON)
# only the program, not what the dependencies would install
set(CPACK_INSTALL_CMAKE_PROJECTS "${PROJECT_BINARY_DIR};${PROJECT_NAME};${ENGINE_COMPONENT};/")

if (WIN32)
	set(CPACK_PACKAGE_FILE_NAME "${ENGINE_ID}-${PROJECT_VERSION}-windows-x64")
	set(CPACK_GENERATOR ZIP)
	find_program(ENGINE_INNO_SETUP_COMPILER ISCC
		PATHS "$ENV{LOCALAPPDATA}/Programs/Inno Setup 7" "$ENV{ProgramFiles}/Inno Setup 7" "$ENV{ProgramFiles\(x86\)}/Inno Setup 7" "$ENV{ProgramFiles\(x86\)}/Inno Setup 6"
		DOC "Inno Setup's compiler, which makes the installer"
	)
	if (ENGINE_INNO_SETUP_COMPILER)
		list(APPEND CPACK_GENERATOR INNOSETUP)
	else()
		message(STATUS "Inno Setup was not found, so there will be no installer")
	endif()
	set(CPACK_INNOSETUP_EXECUTABLE "${ENGINE_INNO_SETUP_COMPILER}")
	set(CPACK_INNOSETUP_ARCHITECTURE x64)
	set(CPACK_INNOSETUP_IGNORE_LICENSE_PAGE ON)
	set(CPACK_INNOSETUP_PROGRAM_MENU_FOLDER ".")
	set(CPACK_INNOSETUP_RUN_EXECUTABLES "${ENGINE_ID}")
	set(CPACK_CREATE_DESKTOP_LINKS "${ENGINE_ID}")
	# for the current user, which needs no administrator
	set(CPACK_INNOSETUP_SETUP_PrivilegesRequired lowest)
	# How a new version finds the old one, so it must never change, even if the name does. The first brace is escaped.
	set(CPACK_INNOSETUP_SETUP_AppId "{{67D09D19-42DC-43F8-80D8-A1A5080EC540}")
	set(CPACK_INNOSETUP_SETUP_MinVersion 10.0)
	configure_file("${CMAKE_CURRENT_LIST_DIR}/installer.iss.in" "${PROJECT_BINARY_DIR}/package/installer.iss" @ONLY)
	set(CPACK_INNOSETUP_EXTRA_SCRIPTS "${PROJECT_BINARY_DIR}/package/installer.iss")
	set(CPACK_INNOSETUP_SETUP_UninstallDisplayIcon "{app}\\${ENGINE_ID}.exe")
	if (ENGINE_ICON)
		set(CPACK_INNOSETUP_ICON_FILE "${ENGINE_ICON}")
	endif()
else()
	string(TOLOWER "${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}" ENGINE_PLATFORM)
	set(CPACK_PACKAGE_FILE_NAME "${ENGINE_ID}-${PROJECT_VERSION}-${ENGINE_PLATFORM}")
	set(CPACK_GENERATOR TGZ)
endif()
include(CPack)
