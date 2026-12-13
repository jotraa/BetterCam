// BetterCamera version, used by the log and by the DLL's version resource (src/version.rc).
#pragma once
#define BC_VER_MAJOR 1
#define BC_VER_MINOR 0
#define BC_VER_PATCH 0
#define BC_STR2(x) #x
#define BC_STR(x) BC_STR2(x)
#define BC_VERSION_STR BC_STR(BC_VER_MAJOR) "." BC_STR(BC_VER_MINOR) "." BC_STR(BC_VER_PATCH)
