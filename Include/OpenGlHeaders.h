#pragma once

// One place that pulls in the OpenGL function declarations, so the rest of the code doesn't care
// which loader the platform uses.
//  - Windows (Visual Studio): the prebuilt glload library in ThirdParty, as before.
//  - Linux and everything else: GLEW from the system packages (libglew-dev).
#ifdef _WIN32
#include "Include/OpenGlHeaders.h"
#else
#include <GL/glew.h>
// glew.h #undefs APIENTRY at its end on Linux, but the code uses it (and glload's
// CODEGEN_FUNCPTR) for the debug callback's calling convention
#ifndef APIENTRY
#define APIENTRY GLAPIENTRY
#endif
#ifndef CODEGEN_FUNCPTR
#define CODEGEN_FUNCPTR GLAPIENTRY
#endif
#endif
