/*-------------------------------------------------------------------------------------------------
 * nanosvg implementation unit.
 *
 * This file exists solely to compile the vendored nanosvg headers (SVG parser and rasterizer). It
 * is only built when SVG support is enabled (meson option "svg").
 *-------------------------------------------------------------------------------------------------*/

#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION

#include "nanosvg.h"
#include "nanosvgrast.h"
