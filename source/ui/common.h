#pragma once
#include "theme.h"
#include <string>

// Layout and small text helpers shared by the browsing screens

namespace ss {

static constexpr int NAV_W    = 84;
static constexpr int CONTENT_X = 108;
static constexpr int CONTENT_R = 1252;
static constexpr int FILTER_Y = 70;
static constexpr int FILTER_H = 40;
static constexpr int CONTENT_Y = 122;
static constexpr int HINT_H   = 36;
static constexpr int CONTENT_B = SCREEN_H - HINT_H;

std::string lowerCase(std::string s);
std::string typeLabel(const std::string& type);   // "movie" -> "Movies"
std::string typeSingular(const std::string& type); // "movie" -> "Movie"
int typeRank(const std::string& type);            // display order of content types
int yearOf(const std::string& releaseInfo);       // 0 when unknown
bool contains(const std::string& haystack, const std::string& needle);

inline SDL_Color withAlpha(SDL_Color c, int a) { return {c.r, c.g, c.b, (Uint8)a}; }

} // namespace ss
