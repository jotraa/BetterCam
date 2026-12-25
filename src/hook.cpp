#include "hook.h"
#include "log.h"
#include "MinHook.h"

bool Hook(void* target, void* detour, void* orig, const char* name) {
    if (MH_CreateHook(target, detour, (void**)orig) != MH_OK || MH_EnableHook(target) != MH_OK) {
        Log("hook %s at %p failed", name, target);
        return false;
    }
    Log("hooked %s at %p", name, target);
    return true;
}
