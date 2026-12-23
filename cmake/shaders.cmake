# Compiles the shaders to SPIR-V while building, with the binaries that Slang releases. The program only ever sees the SPIR-V, so neither
# it nor the build needs Slang itself, which would take most of the time.

set(SLANG_VERSION 2026.10)
if (WIN32)
	set(SLANG_ARCHIVE "slang-${SLANG_VERSION}-windows-x86_64.zip")
	set(SLANG_HASH 4d681fd6c40a028939d4907d714fb633a16895bd7ae8b8ef288401b805c17aa4)
else()
	set(SLANG_ARCHIVE "slang-${SLANG_VERSION}-linux-x86_64-glibc-2.28.tar.gz")
	set(SLANG_HASH e5db0d7b7fddec1ba11e5ab2079db6d706e0087e3e1a5fc9f88f00bb79e70b62)
endif()
FetchContent_Declare(slang_compiler
	URL "https://github.com/shader-slang/slang/releases/download/v${SLANG_VERSION}/${SLANG_ARCHIVE}"
	URL_HASH "SHA256=${SLANG_HASH}"
)
FetchContent_MakeAvailable(slang_compiler)

# Everything named *.vert.slang and *.frag.slang in the directory becomes a file with ".spv" at the end; the others are what they import.
function(compile_shaders target source_directory output_directory)
	set(vkte_directory "${PROJECT_SOURCE_DIR}/dependencies/vkTurboEngine/shaders/vkte")
	file(GLOB modules CONFIGURE_DEPENDS "${source_directory}/*_common.slang" "${vkte_directory}/*.slang")
	file(GLOB shaders CONFIGURE_DEPENDS "${source_directory}/*.vert.slang" "${source_directory}/*.frag.slang")
	set(outputs)
	foreach (shader IN LISTS shaders)
		get_filename_component(name "${shader}" NAME)
		set(stage fragment)
		if (name MATCHES "\\.vert\\.slang$")
			set(stage vertex)
		endif()
		set(output "${output_directory}/${name}.spv")
		# the same options as in vkte's shader_repository.cpp
		add_custom_command(
			OUTPUT "${output}"
			COMMAND "${slang_compiler_SOURCE_DIR}/bin/slangc" "${shader}" -target spirv -profile spirv_1_5 -capability all -entry main -stage ${stage}
				-fvk-use-entrypoint-name -fvk-use-scalar-layout -matrix-layout-column-major -I "${source_directory}" -I "${vkte_directory}" -o "${output}"
			DEPENDS "${shader}" ${modules}
			COMMENT "Compiling ${name}"
			VERBATIM
		)
		list(APPEND outputs "${output}")
	endforeach()
	file(MAKE_DIRECTORY "${output_directory}")
	add_custom_target(${target} DEPENDS ${outputs})
endfunction()
