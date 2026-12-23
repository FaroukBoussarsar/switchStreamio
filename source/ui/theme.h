#pragma once
#include <SDL2/SDL.h>

// Shared look of the app: Stremio-like deep indigo with a purple accent.

static constexpr int SCREEN_W = 1280;
static constexpr int SCREEN_H = 720;

static constexpr SDL_Color BG_BOTTOM      = {12,  11,  17,  255}; // bottom-left of the backdrop gradient
static constexpr SDL_Color BG_TOP         = {28,  25,  66,  255}; // top-right of the backdrop gradient
static constexpr SDL_Color BG_COLOR       = {16,  14,  30,  255};
static constexpr SDL_Color SURFACE        = {255, 255, 255, 14};  // resting controls on the backdrop
static constexpr SDL_Color SURFACE_HI     = {255, 255, 255, 34};  // focused / hovered controls
static constexpr SDL_Color MODAL_BG       = {27,  24,  54,  252};
static constexpr SDL_Color PURPLE         = {123, 91,  245, 255}; // primary accent
static constexpr SDL_Color GREEN          = {34,  179, 101, 255}; // install / play
static constexpr SDL_Color RED            = {220, 58,  72,  255};
static constexpr SDL_Color GOLD           = {245, 197, 24,  255}; // IMDb
static constexpr SDL_Color TEXT_FAINT     = {255, 255, 255, 110};

// Also used by the player overlays
static constexpr SDL_Color CARD_COLOR     = {24,  22,  44,  255};
static constexpr SDL_Color CARD_HL        = {48,  42,  92,  255};
static constexpr SDL_Color ACCENT         = {255, 255, 255, 255};
static constexpr SDL_Color TEXT_PRIMARY   = {255, 255, 255, 240};
static constexpr SDL_Color TEXT_SECONDARY = {178, 174, 204, 255};
