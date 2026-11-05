/*-------------------------------------------------------------------------------------------------
 * stb_image implementation unit.
 *
 * This file exists solely to compile the vendored stb_image header. To keep the binary small, only
 * the PNG decoder is enabled, standard I/O is disabled (minibar reads files into memory itself),
 * failure strings are dropped (stbi_failure_reason() is not used), thread locals are not needed
 * (minibar is single-threaded) and the floating point (HDR/linear) API is disabled. The unit is
 * also compiled with size optimization.
 *-------------------------------------------------------------------------------------------------*/

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_FAILURE_STRINGS
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_ASSERT(x)

#include "stb_image.h"
