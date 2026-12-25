// The game this DLL is built for. Both headers offer the same names in namespace G (fields of the game's objects and
// functions to call), so shared code uses G:: and does not care which edition it is.
#pragma once
#ifdef _WIN64
#include "game.h"            // Enhanced Edition
#else
#include "diamond/game32.h"  // Diamond Edition
#endif
