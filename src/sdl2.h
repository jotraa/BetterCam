// the parts of SDL2's ABI the mod uses (the game links SDL2 statically and exports it by name)
#pragma once
#include <cstdint>

enum : uint32_t {
    SDL_WINDOWEVENT = 0x200,
    SDL_KEYDOWN = 0x300, SDL_KEYUP = 0x301,
    SDL_MOUSEMOTION = 0x400, SDL_MOUSEBUTTONDOWN = 0x401, SDL_MOUSEBUTTONUP = 0x402,
};
enum : uint8_t { SDL_WINDOWEVENT_FOCUS_LOST = 13 };
enum : uint8_t { SDL_BUTTON_LEFT = 1, SDL_BUTTON_RIGHT = 3 };
constexpr uint32_t SDL_TOUCH_MOUSEID = 0xFFFFFFFFu;

struct SDL_WindowEvent { uint32_t type, timestamp, windowID; uint8_t event, p1, p2, p3; int32_t data1, data2; };
struct SDL_Keysym { int32_t scancode; int32_t sym; uint16_t mod; uint32_t unused; };
struct SDL_KeyboardEvent { uint32_t type, timestamp, windowID; uint8_t state, repeat, p2, p3; SDL_Keysym keysym; };
struct SDL_MouseMotionEvent { uint32_t type, timestamp, windowID, which, state; int32_t x, y, xrel, yrel; };
struct SDL_MouseButtonEvent { uint32_t type, timestamp, windowID, which; uint8_t button, state, clicks, p1; int32_t x, y; };

union SDL_Event {
    uint32_t type;
    SDL_WindowEvent window;
    SDL_KeyboardEvent key;
    SDL_MouseMotionEvent motion;
    SDL_MouseButtonEvent button;
    uint8_t padding[56];
};
static_assert(sizeof(SDL_Event) == 56, "SDL2 event size");
static_assert(sizeof(SDL_KeyboardEvent) == 32, "SDL2 keyboard event size");

struct SDL_Window;
