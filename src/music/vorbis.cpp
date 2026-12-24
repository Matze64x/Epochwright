// the implementation of stb_vorbis, which is a file of its own because it defines short names that others use, too
#ifdef _MSC_VER
	#pragma warning(push, 0)
#endif
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include <stb_vorbis.c>
#ifdef _MSC_VER
	#pragma warning(pop)
#endif
