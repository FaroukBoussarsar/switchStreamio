// ─────────────────────────────────────────────
// Image Cache — LRU implementation
// ─────────────────────────────────────────────

#include "image_cache.h"
#include <algorithm>
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>

namespace ss {

ImageCache::ImageCache(SDL_Renderer* renderer, int maxCacheMB)
    : m_renderer(renderer)
    , m_maxBytes(static_cast<size_t>(maxCacheMB) * 1024 * 1024)
{}

ImageCache::~ImageCache() {
    clear();
}

SDL_Texture* ImageCache::get(const std::string& url) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    auto it = m_cache.find(url);
    if (it == m_cache.end()) return nullptr;

    // Move to front of LRU
    m_lruOrder.erase(it->second.second);
    m_lruOrder.push_front(url);
    it->second.second = m_lruOrder.begin();

    return it->second.first.texture.get();
}

// Halve repeatedly before the final resize: a single bilinear pass aliases badly beyond 2x
static SDL_Surface* downscale(SDL_Surface* src, int w, int h) {
    SDL_Surface* cur = SDL_ConvertSurfaceFormat(src, SDL_PIXELFORMAT_ARGB8888, 0);
    while (cur) {
        bool last = cur->w <= w * 2 || cur->h <= h * 2;
        SDL_Surface* next = SDL_CreateRGBSurfaceWithFormat(0, last ? w : cur->w / 2, last ? h : cur->h / 2, 32, SDL_PIXELFORMAT_ARGB8888);
        if (next) SDL_SoftStretchLinear(cur, nullptr, next, nullptr);
        SDL_FreeSurface(cur);
        cur = next;
        if (last) break;
    }
    return cur;
}

SDL_Texture* ImageCache::store(const std::string& url, const void* data, size_t dataSize, int maxW) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    // If already cached, return existing
    if (has(url)) return get(url);

    // Load image from memory
    SDL_RWops* rw = SDL_RWFromConstMem(data, static_cast<int>(dataSize));
    if (!rw) return nullptr;

    SDL_Surface* surface = IMG_Load_RW(rw, 1); // 1 = auto-free RW
    if (!surface) return nullptr;

    SDL_Surface* targetSurface = surface;
    SDL_Surface* downscaled = nullptr;
    // Posters are drawn at most 300x450; downscale oversized images to save RAM/VRAM.
    // Backgrounds and logos ask for a larger limit.
    const int limitW = maxW > 0 ? maxW : 300;
    const int limitH = maxW > 0 ? maxW : 450;
    if (surface->w > limitW || surface->h > limitH) {
        double scale = std::min((double)limitW / surface->w, (double)limitH / surface->h);
        downscaled = downscale(surface, std::max(1, (int)(surface->w * scale)), std::max(1, (int)(surface->h * scale)));
        if (downscaled) targetSurface = downscaled;
    }

    SDL_Texture* rawTex = SDL_CreateTextureFromSurface(m_renderer, targetSurface);
    int w = targetSurface->w;
    int h = targetSurface->h;
    if (downscaled) SDL_FreeSurface(downscaled);
    SDL_FreeSurface(surface);

    if (!rawTex) return nullptr;

    std::shared_ptr<SDL_Texture> texture(rawTex, [](SDL_Texture* t) {
        if (t) SDL_DestroyTexture(t);
    });

    // Estimate memory: width * height * 4 bytes (RGBA)
    size_t estimatedBytes = static_cast<size_t>(w) * h * 4;

    // Evict old entries if needed
    evictIfNeeded(estimatedBytes);

    // Insert into cache
    m_lruOrder.push_front(url);
    CacheEntry entry = { texture, w, h, estimatedBytes };
    m_cache[url] = { entry, m_lruOrder.begin() };
    m_currentBytes += estimatedBytes;

    return texture.get();
}

bool ImageCache::has(const std::string& url) const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_cache.find(url) != m_cache.end();
}

void ImageCache::clear() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    m_cache.clear();
    m_lruOrder.clear();
    m_currentBytes = 0;
}

size_t ImageCache::memoryUsage() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_currentBytes;
}

void ImageCache::evictIfNeeded(size_t newEntryBytes) {
    while (m_currentBytes + newEntryBytes > m_maxBytes && !m_lruOrder.empty()) {
        // Evict least recently used (back of list)
        const std::string& lruUrl = m_lruOrder.back();
        auto it = m_cache.find(lruUrl);
        if (it != m_cache.end()) {
            m_currentBytes -= it->second.first.estimatedBytes;
            m_cache.erase(it);
        }
        m_lruOrder.pop_back();
    }
}

} // namespace ss
