/*-------------------------------------------------------------------------------------------------
 * stb_image implementation unit.
 *
 * This file exists solely to compile the vendored stb_image header. Only the PNG decoder is
 * enabled, and standard I/O is disabled (minibar reads files into memory itself).
 *-------------------------------------------------------------------------------------------------*/

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_ASSERT(x)

#include "stb_image.h"
