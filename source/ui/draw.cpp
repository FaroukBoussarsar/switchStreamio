// SwitchStream — Drawing helpers: cached text, icons, anti-aliased rounded shapes, remote images
#include "../app.h"
#include "theme.h"
#include "icons_asset.h"
#include <algorithm>
#include <cmath>

namespace ss {

// ─── Text ────────────────────────────────────
// Rasterising text and uploading it every frame is expensive on the Switch, so each
// string is rendered once in white and tinted when drawn.

const App::TextEntry* App::textTexture(const std::string& text, TTF_Font* font, int maxW, bool wrap, int maxLines) {
    if (text.empty()) return nullptr;
    if (!font) font = m_fontNormal;

    char prefix[64];
    snprintf(prefix, sizeof(prefix), "%p|%d|%d|%d|", (void*)font, maxW, wrap ? 1 : 0, maxLines);
    std::string key = prefix + text;
    auto it = m_textCache.find(key);
    if (it != m_textCache.end()) {
        it->second.lastFrame = m_frame;
        return &it->second;
    }

    const SDL_Color white = {255, 255, 255, 255};
    SDL_Surface* surface = nullptr;

    // Cut to the first `n` characters without splitting a UTF-8 sequence
    auto firstChars = [](const std::string& s, int n) {
        size_t i = 0;
        while (i < s.size() && n > 0) {
            i++;
            while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80) i++;
            n--;
        }
        return s.substr(0, i);
    };
    auto ellipsize = [&](const std::string& s) {
        int w = 0, extent = 0, count = 0;
        TTF_SizeUTF8(font, s.c_str(), &w, nullptr);
        if (w <= maxW) return s;
        int dots = 0;
        TTF_SizeUTF8(font, "...", &dots, nullptr);
        TTF_MeasureUTF8(font, s.c_str(), std::max(1, maxW - dots), &extent, &count);
        std::string cut = firstChars(s, count);
        while (!cut.empty() && cut.back() == ' ') cut.pop_back();
        return cut + "...";
    };

    if (wrap && maxW > 0) {
        // Greedy word wrap so the last allowed line can end with an ellipsis
        std::string lines, line, word;
        int lineCount = 0;
        bool truncated = false;
        auto pushLine = [&](const std::string& l) {
            if (!lines.empty()) lines += '\n';
            lines += l.empty() ? " " : l;
            lineCount++;
        };
        std::string src = text + "\n";
        for (size_t i = 0; i < src.size() && !truncated; ++i) {
            char c = src[i];
            if (c == '\r') continue;
            if (c != ' ' && c != '\n') { word += c; continue; }
            std::string candidate = line.empty() ? word : line + " " + word;
            int w = 0;
            TTF_SizeUTF8(font, candidate.c_str(), &w, nullptr);
            if (w > maxW && !line.empty()) {
                if (maxLines > 0 && lineCount == maxLines - 1) {
                    pushLine(ellipsize(candidate + " ..."));
                    truncated = true;
                    break;
                }
                pushLine(line);
                line = word;
            } else {
                line = candidate;
            }
            word.clear();
            if (c == '\n') {
                bool more = src.find_first_not_of(" \r\n", i) != std::string::npos;
                if (more && maxLines > 0 && lineCount == maxLines - 1) {
                    pushLine(ellipsize(line + "..."));
                    truncated = true;
                    break;
                }
                pushLine(ellipsize(line));
                line.clear();
                if (!more) break;
            }
        }
        surface = TTF_RenderUTF8_Blended_Wrapped(font, lines.c_str(), white, maxW + 40);
    } else {
        std::string single = text;
        for (char& c : single) {
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        }
        surface = TTF_RenderUTF8_Blended(font, (maxW > 0 ? ellipsize(single) : single).c_str(), white);
    }
    if (!surface) return nullptr;

    TextEntry entry;
    entry.texture = SDL_CreateTextureFromSurface(m_renderer, surface);
    entry.w = surface->w;
    entry.h = surface->h;
    entry.lastFrame = m_frame;
    SDL_FreeSurface(surface);
    if (!entry.texture) return nullptr;
    return &(m_textCache[key] = entry);
}

void App::trimTextCache() {
    m_frame++;
    if (m_textCache.size() < 400) return;
    for (auto it = m_textCache.begin(); it != m_textCache.end();) {
        if (m_frame - it->second.lastFrame > 30) {
            SDL_DestroyTexture(it->second.texture);
            it = m_textCache.erase(it);
        } else {
            ++it;
        }
    }
}

void App::clearTextCache() {
    for (auto& entry : m_textCache) SDL_DestroyTexture(entry.second.texture);
    m_textCache.clear();
}

static void copyTinted(SDL_Renderer* renderer, const SDL_Rect& dst, SDL_Texture* texture, SDL_Color color) {
    SDL_SetTextureColorMod(texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(texture, color.a);
    SDL_RenderCopy(renderer, texture, nullptr, &dst);
}

void App::drawText(const std::string& text, int x, int y, SDL_Color color, TTF_Font* font) {
    drawTextFit(text, x, y, 0, color, font);
}

void App::drawTextCentered(const std::string& text, int cx, int y, SDL_Color color, TTF_Font* font) {
    drawTextFit(text, cx, y, 0, color, font, true);
}

void App::drawTextFit(const std::string& text, int x, int y, int maxW, SDL_Color color, TTF_Font* font, bool centered) {
    const TextEntry* entry = textTexture(text, font, maxW, false, 0);
    if (!entry) return;
    copyTinted(m_renderer, {centered ? x - entry->w / 2 : x, y, entry->w, entry->h}, entry->texture, color);
}

int App::drawTextWrapped(const std::string& text, int x, int y, int wrapWidth,
                         SDL_Color color, TTF_Font* font, int maxHeight) {
    int maxLines = maxHeight > 0 ? std::max(1, maxHeight / TTF_FontLineSkip(font ? font : m_fontNormal)) : 0;
    const TextEntry* entry = textTexture(text, font, wrapWidth, true, maxLines);
    if (!entry) return 0;
    copyTinted(m_renderer, {x, y, entry->w, entry->h}, entry->texture, color);
    return entry->h;
}

int App::textWidth(const std::string& text, TTF_Font* font) {
    const TextEntry* entry = textTexture(text, font, 0, false, 0);
    return entry ? entry->w : 0;
}

// ─── Shapes ──────────────────────────────────

void App::drawRect(int x, int y, int w, int h, SDL_Color color) {
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(m_renderer, color.r, color.g, color.b, color.a);
    SDL_Rect r = {x, y, w, h};
    SDL_RenderDrawRect(m_renderer, &r);
}

void App::drawFilledRect(int x, int y, int w, int h, SDL_Color color) {
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(m_renderer, color.r, color.g, color.b, color.a);
    SDL_Rect r = {x, y, w, h};
    SDL_RenderFillRect(m_renderer, &r);
}

void App::drawGradient(int x, int y, int w, int h, SDL_Color tl, SDL_Color tr, SDL_Color br, SDL_Color bl) {
    float x0 = (float)x, y0 = (float)y, x1 = (float)(x + w), y1 = (float)(y + h);
    SDL_Vertex v[4] = {{{x0, y0}, tl, {0, 0}}, {{x1, y0}, tr, {0, 0}}, {{x1, y1}, br, {0, 0}}, {{x0, y1}, bl, {0, 0}}};
    const int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(m_renderer, nullptr, v, 4, idx, 6);
}

// Points along the outline of a rounded rectangle, clockwise from the top-left corner
static constexpr int CORNER_STEPS = 8;
static constexpr int RING = 4 * (CORNER_STEPS + 1);

static void roundedOutline(float x, float y, float w, float h, float r, SDL_FPoint* out) {
    static float cosines[CORNER_STEPS + 1], sines[CORNER_STEPS + 1];
    static bool ready = false;
    if (!ready) {
        for (int i = 0; i <= CORNER_STEPS; ++i) {
            double a = (3.14159265358979 / 2) * i / CORNER_STEPS;
            cosines[i] = (float)cos(a);
            sines[i] = (float)sin(a);
        }
        ready = true;
    }
    r = std::max(0.0f, std::min(r, std::min(w, h) / 2));
    int n = 0;
    for (int i = 0; i <= CORNER_STEPS; ++i) out[n++] = {x + r - r * cosines[i], y + r - r * sines[i]};
    for (int i = 0; i <= CORNER_STEPS; ++i) out[n++] = {x + w - r + r * sines[i], y + r - r * cosines[i]};
    for (int i = 0; i <= CORNER_STEPS; ++i) out[n++] = {x + w - r + r * cosines[i], y + h - r + r * sines[i]};
    for (int i = 0; i <= CORNER_STEPS; ++i) out[n++] = {x + r - r * sines[i], y + h - r + r * cosines[i]};
}

// The outermost pixel fades to transparent, which gives smooth edges without MSAA
void App::fillRound(float x, float y, float w, float h, float r, SDL_Color color, SDL_Texture* tex, const SDL_FRect* uv) {
    if (w < 2 || h < 2) return;
    SDL_FPoint inner[RING], outer[RING];
    roundedOutline(x + 0.5f, y + 0.5f, w - 1, h - 1, r - 0.5f, inner);
    roundedOutline(x - 0.5f, y - 0.5f, w + 1, h + 1, r + 0.5f, outer);

    SDL_FRect t = uv ? *uv : SDL_FRect{0, 0, 1, 1};
    auto vertex = [&](SDL_FPoint p, Uint8 alpha) {
        float u = std::min(1.0f, std::max(0.0f, (p.x - x) / w)), v = std::min(1.0f, std::max(0.0f, (p.y - y) / h));
        return SDL_Vertex{p, {color.r, color.g, color.b, alpha}, {t.x + u * t.w, t.y + v * t.h}};
    };

    static SDL_Vertex v[1 + 2 * RING];
    static int idx[9 * RING];
    v[0] = vertex({x + w / 2, y + h / 2}, color.a);
    int n = 0;
    for (int i = 0; i < RING; ++i) {
        v[1 + i] = vertex(inner[i], color.a);
        v[1 + RING + i] = vertex(outer[i], 0);
        int a = 1 + i, b = 1 + (i + 1) % RING, oa = a + RING, ob = b + RING;
        const int tri[9] = {0, a, b, a, oa, ob, a, ob, b};
        for (int k : tri) idx[n++] = k;
    }
    if (tex) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(m_renderer, tex, v, 1 + 2 * RING, idx, n);
}

void App::strokeRound(float x, float y, float w, float h, float r, float t, SDL_Color color) {
    if (w < 2 || h < 2) return;
    const float offsets[4] = {-0.5f, 0.5f, t - 0.5f, t + 0.5f};
    static SDL_Vertex v[4 * RING];
    static int idx[18 * RING];
    int n = 0;
    for (int ring = 0; ring < 4; ++ring) {
        SDL_FPoint pts[RING];
        float o = offsets[ring];
        roundedOutline(x + o, y + o, w - 2 * o, h - 2 * o, r - o, pts);
        Uint8 alpha = (ring == 1 || ring == 2) ? color.a : 0;
        for (int i = 0; i < RING; ++i) {
            v[ring * RING + i] = {pts[i], {color.r, color.g, color.b, alpha}, {0, 0}};
            if (ring == 3) continue;
            int a = ring * RING + i, b = ring * RING + (i + 1) % RING;
            const int tri[6] = {a, b, a + RING, b, b + RING, a + RING};
            for (int k : tri) idx[n++] = k;
        }
    }
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(m_renderer, nullptr, v, 4 * RING, idx, n);
}

void App::drawRoundRect(int x, int y, int w, int h, int r, SDL_Color color) {
    strokeRound((float)x, (float)y, (float)w, (float)h, (float)r, 1.0f, color);
}

void App::drawFilledRoundRect(int x, int y, int w, int h, int r, SDL_Color color) {
    fillRound((float)x, (float)y, (float)w, (float)h, (float)r, color);
}

void App::drawIcon(Icon icon, int cx, int cy, int size, SDL_Color color, double angle) {
    if (!m_iconTexture) return;
    SDL_SetTextureColorMod(m_iconTexture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(m_iconTexture, color.a);
    SDL_Rect src = {(int)icon * kIconCell, 0, kIconCell, kIconCell};
    SDL_Rect dst = {cx - size / 2, cy - size / 2, size, size};
    SDL_RenderCopyEx(m_renderer, m_iconTexture, &src, &dst, angle, nullptr, SDL_FLIP_NONE);
}

// ─── Remote images ───────────────────────────

std::string App::imageKey(const std::string& url, int maxW) {
    return maxW > 0 ? url + "#" + std::to_string(maxW) : url;
}

// Returns the texture, or nullptr while it is being fetched (or if it failed)
SDL_Texture* App::image(const std::string& url, int maxW) {
    if (url.empty() || !m_imageCache) return nullptr;
    std::string key = imageKey(url, maxW);
    if (SDL_Texture* tex = m_imageCache->get(key)) return tex;

    {
        std::lock_guard<std::mutex> lock(m_downloadedMutex);
        if (m_failedPosters.count(url) || !m_loadingPosters.insert(url).second) return nullptr;
    }
    {
        // What is on screen now goes ahead of anything prequeued
        std::lock_guard<std::mutex> lock(m_downloadQueueMutex);
        m_downloadQueue.insert(m_downloadQueue.begin(), {url, maxW});
    }
    m_downloadQueueCV.notify_one();
    return nullptr;
}

} // namespace ss
