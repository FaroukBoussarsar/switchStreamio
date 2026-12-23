// SwitchStream — Browsing shell: navigation, filter bar, touch targets, overlays and background jobs
#include "../app.h"
#include "../net/youtube.h"
#include "common.h"
#include <algorithm>
#include <cmath>

namespace ss {

// ─── Text helpers ────────────────────────────

std::string lowerCase(std::string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

std::string typeSingular(const std::string& type) {
    if (type == "tv") return "Live TV";
    if (type == "youtube") return "YouTube";
    if (type.empty()) return "Other";
    std::string s = type;
    s[0] = (char)toupper((unsigned char)s[0]);
    return s;
}

std::string typeLabel(const std::string& type) {
    if (type == "movie") return "Movies";
    if (type == "channel") return "Channels";
    if (type == "other") return "Other";
    return typeSingular(type);
}

int typeRank(const std::string& type) {
    if (type == "movie") return 0;
    if (type == "series") return 1;
    if (type == "channel") return 2;
    if (type == "tv") return 3;
    return 4;
}

int yearOf(const std::string& s) {
    for (size_t i = 0; i + 4 <= s.size(); ++i) {
        if (isdigit((unsigned char)s[i]) && isdigit((unsigned char)s[i + 1]) && isdigit((unsigned char)s[i + 2]) &&
            isdigit((unsigned char)s[i + 3])) {
            int year = atoi(s.substr(i, 4).c_str());
            if (year >= 1880 && year <= 2100) return year;
        }
    }
    return 0;
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

// ─── Scrolling ───────────────────────────────

void App::Scroller::reveal(float top, float bottom, float view) {
    if (free) return;
    if (bottom > target + view) target = bottom - view;
    if (top < target) target = top;
}

void App::Scroller::drag(float delta) {
    free = held = true;
    pos = target = std::min(maxPos, std::max(0.0f, target - delta));
    velocity = -delta;
}

void App::Scroller::tick(float contentSize, float view) {
    maxPos = std::max(0.0f, contentSize - view);
    if (held) {
        held = false;
    } else if (free && std::fabs(velocity) > 0.5f) {
        target += velocity; // glide after the finger lifts
        velocity *= 0.94f;
    }
    target = std::min(maxPos, std::max(0.0f, target));
    pos += (target - pos) * 0.25f;
    if (std::fabs(target - pos) < 0.5f) pos = target;
}

void App::selectionMoved() {
    m_scroll.free = m_panelScroll.free = m_dropScroll.free = false;
    for (auto& s : m_rowScroll) s.second.free = false;
}

void App::scrollBy(int dx, int dy) {
    if (m_dragAccumX == 0 && m_dragAccumY == 0) m_dragAxis = 0; // a new drag just started
    m_dragAccumX += dx;
    m_dragAccumY += dy;
    if (m_dragAxis == 0 && std::max(abs(m_dragAccumX), abs(m_dragAccumY)) >= 3) {
        m_dragAxis = abs(m_dragAccumX) > abs(m_dragAccumY) ? 1 : 2;
    }
    if (m_showClearCacheModal || m_showStreamWarningPopup || !m_confirmUninstallUrl.empty() || m_ytOpening || addonBusy()) return;

    if (m_dropdown >= 0) {
        m_dropScroll.drag((float)dy);
    } else if (m_screen == Screen::DETAIL) {
        m_panelScroll.drag((float)dy);
    } else if (m_dragAxis == 1) {
        SDL_Point start = {m_touchStartX, m_touchStartY};
        for (size_t i = 0; i < m_rowRects.size(); ++i) {
            if (SDL_PointInRect(&start, &m_rowRects[i])) m_rowScroll[m_rowRectIds[i]].drag((float)dx);
        }
    } else if (m_dragAxis == 2) {
        m_scroll.drag((float)dy);
    }
}

// ─── Touch targets ───────────────────────────

void App::hit(int x, int y, int w, int h, std::function<void()> tap, std::function<void()> hold) {
    SDL_Rect rect = {x, y, w, h}, visible;
    if (!SDL_IntersectRect(&rect, &m_clip, &visible)) return;
    m_hits.push_back({visible, std::move(tap), std::move(hold)});
}

void App::activateHit(int x, int y, bool longPress) {
    SDL_Point p = {x, y};
    for (int i = (int)m_hits.size() - 1; i >= 0; --i) {
        if (!SDL_PointInRect(&p, &m_hits[i].rect)) continue;
        auto action = longPress ? m_hits[i].hold : m_hits[i].tap; // copy: the list may change while it runs
        if (action) action();
        return;
    }
}

void App::setClip(int x, int y, int w, int h) {
    m_clip = {x, y, w, h};
    SDL_RenderSetClipRect(m_renderer, &m_clip);
}

void App::clearClip() {
    m_clip = {0, 0, SCREEN_W, SCREEN_H};
    SDL_RenderSetClipRect(m_renderer, nullptr);
}

// ─── Navigation ──────────────────────────────

struct NavEntry {
    Screen screen;
    Icon icon;
    const char* label;
};
static const NavEntry NAV[] = {
    {Screen::HOME, Icon::HOME, "Board"},
    {Screen::DISCOVER, Icon::DISCOVER, "Discover"},
    {Screen::YOUTUBE, Icon::YOUTUBE, "YouTube"},
    {Screen::LIBRARY, Icon::LIBRARY, "Library"},
    {Screen::ADDONS, Icon::ADDONS, "Addons"},
    {Screen::SETTINGS, Icon::SETTINGS, "Settings"},
};
static constexpr int NAV_COUNT = sizeof(NAV) / sizeof(NAV[0]);

void App::goTo(Screen screen) {
    m_dropdown = -1;
    m_zone = Zone::CONTENT;
    if (screen == m_screen) return;
    m_screen = screen;
    m_filters.clear();
    m_filterIndex = 0;
    m_scroll.reset();
    for (int i = 0; i < NAV_COUNT; ++i) {
        if (NAV[i].screen == screen) m_navIndex = i;
    }
    if (screen == Screen::LIBRARY) m_libraryDirty = true;
    if (screen == Screen::HOME) m_homeDisplayDirty = true;
    if (screen == Screen::SETTINGS) {
        m_settingsIndex = 0;
        updateCacheSizes();
    }
}

void App::openItem(const MetaItem& item, const std::string& originUrl, const std::string& originName) {
    if (item.id.rfind(youtube::ID_PREFIX, 0) == 0) return openYouTube(item.id.substr(4), &item);
    if (item.id.rfind(youtube::CHANNEL_PREFIX, 0) == 0) return openChannel(item);
    static const char* const YASTREAM_IDS[] = {"kisskh:", "onetouchtv:", "idrama:", "mkvdrama:", "kkphim:", "ophim:"};
    std::string name = originName;
    if (originUrl.empty()) {
        for (const char* prefix : YASTREAM_IDS) {
            if (item.id.rfind(prefix, 0) == 0) name = "yastream";
        }
    }
    if (item.id.rfind("zee5:", 0) == 0 || item.id.rfind("sliv:", 0) == 0 || item.id.rfind("mx:", 0) == 0) name = "Indian Live TV";

    // Items only their own addon understands start with that addon's streams
    bool standardId = item.id.rfind("tt", 0) == 0 || item.id.rfind("tmdb:", 0) == 0;
    bool ownStreams = !standardId && (m_addonManager.isStreamAndCatalogAddon(originUrl) || m_addonManager.isStreamAndCatalogAddon(name));
    MetaItem copy = item; // `item` may live in a list that changes below
    {
        std::lock_guard<std::mutex> lock(m_streamsMutex);
        m_detailOriginAddonUrl = ownStreams ? originUrl : "";
        m_detailOriginAddonName = ownStreams ? name : "";
        m_detailFromStreamAndCatalogAddon = ownStreams;
        m_detailShowAllAddons = !ownStreams;
        m_detailMeta = copy;
    }
    m_detailAddonFilter.clear();
    m_panelScroll.reset();
    m_dropdown = -1;
    m_detailReturn = m_screen;
    loadDetail(copy.type, copy.id);
    m_screen = Screen::DETAIL;
}

void App::toggleLibrary(const MetaItem& item) {
    if (item.id.rfind(youtube::CHANNEL_PREFIX, 0) == 0) return toggleFollow(item);
    m_library.toggleBookmark(item.id, item.type, item.name, item.poster);
    m_library.save(LIB_FILE);
    m_libraryDirty = true;
    const LibraryItem* saved = m_library.getItem(item.id);
    toast(item.name + (saved && saved->bookmarked ? " added to your library" : " removed from your library"));
}

// Titles in Continue Watching, and watched ones in the library
const MetaItem* App::watchedSelection() const {
    if (m_zone != Zone::CONTENT) return nullptr;
    if (m_screen == Screen::HOME && m_homeRowIndex < (int)m_cachedDisplayCatalogs.size()) {
        const CatalogRow& row = m_cachedDisplayCatalogs[m_homeRowIndex];
        if (row.watching && m_homeColIndex < (int)row.items.size()) return &row.items[m_homeColIndex];
    }
    if (m_screen == Screen::LIBRARY && m_libraryIndex < (int)m_libraryView.size()) {
        const LibraryItem* saved = m_library.getItem(m_libraryView[m_libraryIndex].id);
        if (saved && saved->progress > 0) return &m_libraryView[m_libraryIndex];
    }
    return nullptr;
}

void App::clearWatched(const MetaItem& item) {
    m_library.clearProgress(item.id);
    m_library.save(LIB_FILE);
    m_libraryDirty = true;
    m_homeDisplayDirty = true;
    toast(item.name + " removed from watched");
}

// ─── Background jobs ─────────────────────────

void App::runTask(std::function<void()> fn) {
    for (auto it = m_tasks.begin(); it != m_tasks.end();) {
        if (*it->done) {
            it->thread.join();
            it = m_tasks.erase(it);
        } else {
            ++it;
        }
    }
    auto done = std::make_shared<std::atomic<bool>>(false);
    Task task;
    task.done = done;
    task.thread = std::thread([fn = std::move(fn), done]() {
        fn();
        *done = true;
    });
    m_tasks.push_back(std::move(task));
}

void App::toast(const std::string& text, bool error) {
    std::lock_guard<std::mutex> lock(m_toastMutex);
    m_toast = text;
    m_toastError = error;
    m_toastTime = SDL_GetTicks();
}

// ─── Input ───────────────────────────────────

// Adds the left stick to the D-pad and repeats held directions
u64 App::navigationInput(u64 kDown, u64 kHeld) {
    u64 held = 0;
#ifdef __SWITCH__
    if (kHeld & HidNpadButton_AnyUp) held = HidNpadButton_Up;
    else if (kHeld & HidNpadButton_AnyDown) held = HidNpadButton_Down;
    else if (kHeld & HidNpadButton_AnyLeft) held = HidNpadButton_Left;
    else if (kHeld & HidNpadButton_AnyRight) held = HidNpadButton_Right;
#else
    (void)kHeld;
#endif
    static u64 last = 0;
    static uint32_t next = 0;
    uint32_t now = SDL_GetTicks();
    kDown &= ~(u64)(HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right);
    if (held != last) {
        last = held;
        next = now + 350;
        kDown |= held;
    } else if (held && (int32_t)(now - next) >= 0) {
        next = now + 90;
        kDown |= held;
    }
    return kDown;
}

void App::activateFilter(int index) {
    if (index < 0 || index >= (int)m_filters.size()) return;
    m_filterIndex = index;
    if (!m_filters[index].options.empty()) {
        m_dropdown = index;
        m_dropdownIndex = std::max(0, m_filters[index].selected);
        m_dropScroll.reset();
    } else if (auto action = m_filters[index].action) {
        action();
    }
}

// Steps through the options of the first dropdown (ZL / ZR)
void App::cycleFilter(int delta) {
    if (m_filters.empty() || m_filters[0].options.size() < 2) return;
    int count = (int)m_filters[0].options.size();
    auto select = m_filters[0].onSelect;
    select((m_filters[0].selected + delta + count) % count);
    selectionMoved();
}

void App::handleUiInput(u64 kDown) {
    if (!kDown || addonBusy()) return;
    if (m_ytOpening) {
        if (kDown & HidNpadButton_B) cancelYouTube();
        return;
    }
    const bool left = kDown & HidNpadButton_Left, right = kDown & HidNpadButton_Right;
    const bool up = kDown & HidNpadButton_Up, down = kDown & HidNpadButton_Down;
    const bool a = kDown & HidNpadButton_A, b = kDown & HidNpadButton_B;
    if (left || right || up || down) selectionMoved();

    if (!m_confirmUninstallUrl.empty()) {
        if (left || right) m_confirmIndex = 1 - m_confirmIndex;
        if (a && m_confirmIndex == 1) uninstallAddonAsync(m_confirmUninstallUrl, m_confirmUninstallName);
        if (a || b) m_confirmUninstallUrl.clear();
        return;
    }
    if (m_showStreamWarningPopup) {
        if (left || right) m_streamWarningIndex = 1 - m_streamWarningIndex;
        if (a && m_streamWarningIndex == 1) {
            m_addonManager.setSuppressStreamAddonWarning(true);
            m_addonManager.saveConfig(CONFIG_FILE);
        }
        if (a || b) m_showStreamWarningPopup = false;
        return;
    }
    if (m_showClearCacheModal) {
        if (up) m_clearCacheItemIndex = (m_clearCacheItemIndex + 3) % 4;
        if (down) m_clearCacheItemIndex = (m_clearCacheItemIndex + 1) % 4;
        if (a) {
            bool* flags[] = {&m_clearPosters, &m_clearLogs, &m_clearHomeCache, &m_clearHistory};
            *flags[m_clearCacheItemIndex] = !*flags[m_clearCacheItemIndex];
        }
        if (kDown & HidNpadButton_X) runCacheCleanup();
        if (b) m_showClearCacheModal = false;
        return;
    }
    if (m_dropdown >= 0) {
        if (m_dropdown >= (int)m_filters.size()) {
            m_dropdown = -1;
            return;
        }
        int count = (int)m_filters[m_dropdown].options.size();
        int step = kDown & HidNpadButton_L ? -5 : kDown & HidNpadButton_R ? 5 : up ? -1 : down ? 1 : 0;
        if (step) selectionMoved();
        m_dropdownIndex = std::min(count - 1, std::max(0, m_dropdownIndex + step));
        if (a) {
            auto select = m_filters[m_dropdown].onSelect;
            m_dropdown = -1;
            select(m_dropdownIndex);
        } else if (b) {
            m_dropdown = -1;
        }
        return;
    }
    if (m_screen == Screen::DETAIL) {
        inputDetail(kDown);
        return;
    }

    if (kDown & HidNpadButton_Y) {
        if (m_screen == Screen::ADDONS) promptAddAddon();
        else if (m_screen == Screen::YOUTUBE) promptYouTube();
        else promptSearch();
        return;
    }
    if (kDown & (HidNpadButton_L | HidNpadButton_R)) {
        int delta = kDown & HidNpadButton_L ? NAV_COUNT - 1 : 1;
        goTo(NAV[(m_navIndex + delta) % NAV_COUNT].screen);
        return;
    }
    if (kDown & HidNpadButton_ZL) return cycleFilter(-1);
    if (kDown & HidNpadButton_ZR) return cycleFilter(1);
    if (kDown & HidNpadButton_Minus) {
        if (const MetaItem* item = watchedSelection()) return clearWatched(MetaItem(*item));
    }
    if ((kDown & HidNpadButton_Minus) && m_screen == Screen::HOME) {
        toast("Refreshing the board");
        refreshHome();
        return;
    }

    if ((kDown & HidNpadButton_Minus) && m_screen == Screen::YOUTUBE) return youTubeMinus();

    if (m_zone == Zone::NAV) {
        if (up) m_navIndex = std::max(0, m_navIndex - 1);
        if (down) m_navIndex = std::min(NAV_COUNT - 1, m_navIndex + 1);
        if (a || right) goTo(NAV[m_navIndex].screen);
        else if (b) {
            if (m_screen == Screen::HOME) toast("Press + to exit SwitchStream");
            else goTo(Screen::HOME);
        }
        return;
    }
    if (b) {
        if (m_zone == Zone::FILTERS) m_zone = Zone::CONTENT;
        else if (m_screen == Screen::YOUTUBE && leaveChannel()) return;
        else if (m_screen != Screen::HOME) goTo(Screen::HOME);
        else m_zone = Zone::NAV;
        return;
    }
    if (m_zone == Zone::FILTERS) {
        if (left && m_filterIndex == 0) m_zone = Zone::NAV;
        else if (left) m_filterIndex--;
        if (right) m_filterIndex = std::min((int)m_filters.size() - 1, m_filterIndex + 1);
        if (down) m_zone = Zone::CONTENT;
        if (a) activateFilter(m_filterIndex);
        return;
    }
    inputContent(kDown);
}

// ─── Rendering ───────────────────────────────

void App::renderUi() {
    if (m_reloadHome.exchange(false)) loadHomeCatalogs(true);
    updateYouTube();
    if (m_screen == Screen::PLAYER) return renderPlayer(); // a YouTube video just started

    m_hits.clear();
    m_filters.clear();
    m_rowRects.clear();
    m_rowRectIds.clear();
    clearClip();

    const SDL_Color mid = {(Uint8)((BG_BOTTOM.r + BG_TOP.r) / 2), (Uint8)((BG_BOTTOM.g + BG_TOP.g) / 2),
                           (Uint8)((BG_BOTTOM.b + BG_TOP.b) / 2), 255};
    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 255);
    SDL_RenderClear(m_renderer);
    drawGradient(0, 0, SCREEN_W, SCREEN_H, mid, BG_TOP, mid, BG_BOTTOM);

    if (m_screen == Screen::DETAIL) {
        renderDetail();
    } else {
        switch (m_screen) {
        case Screen::HOME:     renderHome(); break;
        case Screen::DISCOVER: renderDiscover(); break;
        case Screen::SEARCH:   renderSearch(); break;
        case Screen::YOUTUBE:  renderYouTube(); break;
        case Screen::LIBRARY:  renderLibrary(); break;
        case Screen::ADDONS:   renderAddons(); break;
        case Screen::SETTINGS: renderSettings(); break;
        default: break;
        }
        clearClip();
        renderTopBar();
        renderSideNav();
        renderFilterBar(); // last: an open dropdown covers the rest
    }
    clearClip();
    renderHints();
    renderOverlays();
    renderResourceHUD();
}

void App::renderSideNav() {
    const int itemH = 82, top = 110;
    drawFilledRect(0, 0, NAV_W, SCREEN_H, {0, 0, 0, 46});
    drawIcon(Icon::PLAY, NAV_W / 2 + 1, 34, 30, PURPLE);

    for (int i = 0; i < NAV_COUNT; ++i) {
        const bool current = NAV[i].screen == m_screen;
        const bool focused = m_zone == Zone::NAV && i == m_navIndex;
        const int y = top + i * itemH;
        if (focused) fillRound(6, (float)y, NAV_W - 12, itemH - 8, 14, SURFACE_HI);
        const SDL_Color color = current ? PURPLE : focused ? TEXT_PRIMARY : withAlpha(TEXT_PRIMARY, 130);
        drawIcon(NAV[i].icon, NAV_W / 2, y + 26, 30, color);
        drawTextFit(NAV[i].label, NAV_W / 2, y + 45, NAV_W - 8, current ? TEXT_PRIMARY : color, m_fontSmall, true);
        if (current) fillRound(0, (float)y + 18, 4, 38, 2, PURPLE);
        hit(0, y, NAV_W, itemH, [this, i]() { goTo(NAV[i].screen); });
    }
}

void App::renderTopBar() {
    std::string title;
    for (const NavEntry& entry : NAV) {
        if (entry.screen == m_screen) title = entry.label;
    }
    if (m_screen == Screen::SEARCH) title = "Search";
    drawText(title, CONTENT_X, 15, TEXT_PRIMARY, m_fontLarge);

    const int w = 480, h = 42, x = (SCREEN_W - w) / 2 + 20, y = 12;
    fillRound(x, y, w, h, h / 2, {255, 255, 255, 20});
    const bool onYouTube = m_screen == Screen::YOUTUBE;
    const std::string query = onYouTube ? m_yt.query : m_screen == Screen::SEARCH ? m_searchQuery : "";
    const bool hasQuery = !query.empty();
    drawTextFit(hasQuery ? query : onYouTube ? "Search YouTube..." : "Search movies, series, channels...", x + 22, y + 9, w - 80,
                hasQuery ? TEXT_PRIMARY : TEXT_FAINT, m_fontNormal);
    drawIcon(Icon::SEARCH, x + w - 26, y + h / 2, 24, TEXT_SECONDARY);
    hit(x, y, w, h, [this, onYouTube]() { onYouTube ? promptYouTube() : promptSearch(); });

    if (m_screen == Screen::HOME && m_loadingHome) {
        drawText("Updating...", CONTENT_R - textWidth("Updating...", m_fontSmall), 24, TEXT_FAINT, m_fontSmall);
    }
}

void App::renderFilterBar() {
    if (m_filterIndex >= (int)m_filters.size()) m_filterIndex = std::max(0, (int)m_filters.size() - 1);
    if (m_filters.empty() && m_zone == Zone::FILTERS) m_zone = Zone::CONTENT;

    int x = CONTENT_X;
    int dropX = 0, dropW = 0;
    for (int i = 0; i < (int)m_filters.size(); ++i) {
        const Filter& f = m_filters[i];
        const bool dropdown = !f.options.empty();
        const bool focused = (m_zone == Zone::FILTERS && i == m_filterIndex) || i == m_dropdown;
        std::string value = f.label;
        if (dropdown) value = f.selected >= 0 && f.selected < (int)f.options.size() ? f.options[f.selected] : f.label;

        const int textW = std::min(230, textWidth(value, m_fontNormal));
        const int w = std::max(dropdown ? 150 : 0, textW + 62);
        fillRound(x, FILTER_Y, w, FILTER_H, FILTER_H / 2, focused ? PURPLE : SURFACE_HI);
        if (dropdown) {
            drawTextFit(value, x + 20, FILTER_Y + 8, 230, TEXT_PRIMARY, m_fontNormal);
            drawIcon(Icon::CHEVRON, x + w - 22, FILTER_Y + FILTER_H / 2, 20, TEXT_PRIMARY, i == m_dropdown ? 180 : 0);
        } else {
            drawIcon(f.icon, x + 24, FILTER_Y + FILTER_H / 2, 20, TEXT_PRIMARY);
            drawTextFit(value, x + 42, FILTER_Y + 8, 230, TEXT_PRIMARY, m_fontNormal);
        }
        if (focused) strokeRound(x - 2.0f, FILTER_Y - 2.0f, w + 4.0f, FILTER_H + 4.0f, FILTER_H / 2 + 2.0f, 2, TEXT_PRIMARY);
        hit(x, FILTER_Y - 4, w, FILTER_H + 8, [this, i]() {
            m_zone = Zone::FILTERS;
            activateFilter(i);
        });
        if (i == m_dropdown) {
            dropX = x;
            dropW = std::max(w, 260);
        }
        x += w + 12;
    }
    if (m_dropdown < 0 || m_dropdown >= (int)m_filters.size()) return;

    // The open dropdown covers everything: tapping outside closes it
    const Filter& f = m_filters[m_dropdown];
    m_hits.clear();
    drawFilledRect(0, 0, SCREEN_W, SCREEN_H, {0, 0, 0, 120});
    hit(0, 0, SCREEN_W, SCREEN_H, [this]() { m_dropdown = -1; });

    const int rowH = 44, count = (int)f.options.size();
    const int visible = std::min(11, count);
    const int y = FILTER_Y + FILTER_H + 8, h = visible * rowH;
    for (const auto& option : f.options) dropW = std::max(dropW, std::min(420, textWidth(option, m_fontNormal) + 80));
    dropX = std::min(dropX, CONTENT_R - dropW);
    fillRound(dropX, y, dropW, h + 16, 14, MODAL_BG);
    strokeRound(dropX, y, dropW, h + 16, 14, 1, SURFACE_HI);

    m_dropScroll.reveal((float)m_dropdownIndex * rowH, (float)(m_dropdownIndex + 1) * rowH, (float)h);
    m_dropScroll.tick((float)count * rowH, (float)h);
    setClip(dropX, y + 8, dropW, h);
    for (int i = 0; i < count; ++i) {
        const int ry = y + 8 + i * rowH - (int)m_dropScroll.pos;
        if (ry + rowH < y || ry > y + h + 8) continue;
        if (i == m_dropdownIndex) fillRound(dropX + 8, ry + 1, dropW - 16, rowH - 2, 10, SURFACE_HI);
        drawTextFit(f.options[i], dropX + 24, ry + 10, dropW - 72, i == f.selected ? TEXT_PRIMARY : TEXT_SECONDARY, m_fontNormal);
        if (i == f.selected) drawIcon(Icon::CHECK, dropX + dropW - 28, ry + rowH / 2, 20, PURPLE);
        hit(dropX, ry, dropW, rowH, [this, i, select = f.onSelect]() {
            m_dropdown = -1;
            m_zone = Zone::CONTENT;
            selectionMoved();
            select(i);
        });
    }
    clearClip();
    drawScrollbar(m_dropScroll, dropX + dropW - 6, y + 12, h - 8);
}

void App::drawScrollbar(const Scroller& s, int x, int y, int h) {
    if (s.maxPos < 1) return;
    float size = std::max(30.0f, h * h / (h + s.maxPos));
    fillRound(x, y + (h - size) * (s.pos / s.maxPos), 4, size, 2, SURFACE_HI);
}

void App::renderHints() {
    struct Hint {
        const char* button;
        const char* text;
    };
    std::vector<Hint> hints;
    if (m_dropdown >= 0) {
        hints = {{"A", "Select"}, {"B", "Close"}};
    } else if (m_screen == Screen::DETAIL) {
        std::lock_guard<std::mutex> lock(m_streamsMutex);
        const bool episodes = !m_detailEpisodes.empty() && m_detailFocus == DetailFocus::EPISODES;
        hints = {{"A", episodes ? "Show streams" : "Play"}, {"B", "Back"}, {"X", "Library"}};
        if (episodes && m_detailSeasons.size() > 1) hints.push_back({"L/R", "Season"});
        if (!episodes) hints.push_back({"ZL/ZR", "Filter by addon"});
        if (m_detailFromStreamAndCatalogAddon) hints.push_back({"Y", m_detailShowAllAddons ? "This source only" : "All sources"});
    } else {
        switch (m_screen) {
        case Screen::ADDONS:
            if (m_addonTab == 0) hints = {{"A", "Enable / disable"}, {"X", "Uninstall"}, {"Y", "Add addon by URL"}};
            else hints = {{"A", "Install"}, {"Y", "Add addon by URL"}};
            break;
        case Screen::YOUTUBE:
            if (!m_yt.items.empty() && m_yt.items[0].id.rfind(youtube::CHANNEL_PREFIX, 0) == 0) {
                hints = {{"A", "Open channel"}, {"X", m_yt.view == YouTubeView::CHANNELS ? "Unfollow" : "Follow / unfollow"}};
            } else if (m_yt.view == YouTubeView::CHANNEL) {
                hints = {{"A", "Play"}, {"B", "Back"}, {"X", "Library"}, {"-", followsChannel(m_yt.channel.channelId) ? "Unfollow" : "Follow"}};
            } else {
                hints = {{"A", "Play"}, {"X", "Library"}, {"-", "Open channel"}};
            }
            hints.push_back({"Y", "Search"});
            hints.push_back({"ZL/ZR", "Browse"});
            break;
        case Screen::SETTINGS: hints = {{"A", "Change"}, {"Y", "Search"}}; break;
        case Screen::SEARCH:
            if (m_searchQuery.empty()) hints = {{"A", "Search again"}, {"X", "Forget"}, {"Y", "Search"}};
            else hints = {{"A", "Open"}, {"X", "Library"}, {"Y", "New search"}, {"ZL/ZR", "Type"}};
            break;
        case Screen::HOME: hints = {{"A", "Open"}, {"X", "Library"}, {"Y", "Search"}, {"ZL/ZR", "Type"}, {"-", watchedSelection() ? "Remove from watched" : "Refresh"}}; break;
        default:
            hints = {{"A", "Open"}, {"X", "Library"}, {"Y", "Search"}, {"ZL/ZR", "Filter"}};
            if (watchedSelection()) hints.push_back({"-", "Remove from watched"});
            break;
        }
        hints.push_back({"L/R", "Section"});
    }

    const int y = SCREEN_H - HINT_H;
    int x = m_screen == Screen::DETAIL ? 56 : CONTENT_X;
    if (m_screen != Screen::DETAIL) drawFilledRect(NAV_W, y, SCREEN_W - NAV_W, HINT_H, {0, 0, 0, 46});
    const int right = m_addonManager.getShowResourceMonitor() ? 740 : SCREEN_W; // the monitor sits on the right
    for (const Hint& hint : hints) {
        const int w = std::max(24, textWidth(hint.button, m_fontSmall) + 14);
        if (x + w + 8 + textWidth(hint.text, m_fontSmall) > right) break;
        fillRound(x, y + 6, w, 24, 12, SURFACE_HI);
        drawTextCentered(hint.button, x + w / 2, y + 8, TEXT_PRIMARY, m_fontSmall);
        drawText(hint.text, x + w + 8, y + 8, TEXT_SECONDARY, m_fontSmall);
        x += w + 8 + textWidth(hint.text, m_fontSmall) + 22;
    }
}

void App::renderOverlays() {
    // Darkens the screen and disables everything registered so far
    auto beginModal = [this](int w, int h) {
        m_hits.clear();
        hit(0, 0, SCREEN_W, SCREEN_H, nullptr);
        drawFilledRect(0, 0, SCREEN_W, SCREEN_H, {0, 0, 0, 170});
        SDL_Rect r = {(SCREEN_W - w) / 2, (SCREEN_H - h) / 2, w, h};
        fillRound(r.x, r.y, w, h, 20, MODAL_BG);
        strokeRound(r.x, r.y, w, h, 20, 1, SURFACE_HI);
        return r;
    };
    auto button = [this](int x, int y, int w, const std::string& text, SDL_Color color, bool focused, std::function<void()> tap) {
        fillRound(x, y, w, 46, 23, focused ? color : SURFACE_HI);
        if (focused) strokeRound(x - 2.0f, y - 2.0f, w + 4.0f, 50, 25, 2, TEXT_PRIMARY);
        drawTextFit(text, x + w / 2, y + 11, w - 20, TEXT_PRIMARY, m_fontNormal, true);
        hit(x, y, w, 46, std::move(tap));
    };

    if (!m_confirmUninstallUrl.empty()) {
        SDL_Rect r = beginModal(560, 220);
        drawTextFit("Uninstall " + m_confirmUninstallName + "?", r.x + 36, r.y + 30, r.w - 72, TEXT_PRIMARY, m_fontLarge);
        drawTextWrapped("Its catalogs and streams will no longer be available. You can install it again at any time.", r.x + 36,
                        r.y + 76, r.w - 72, TEXT_SECONDARY, m_fontSmall);
        button(r.x + 36, r.y + 150, 236, "Cancel", PURPLE, m_confirmIndex == 0, [this]() { m_confirmUninstallUrl.clear(); });
        button(r.x + 288, r.y + 150, 236, "Uninstall", RED, m_confirmIndex == 1, [this]() {
            uninstallAddonAsync(m_confirmUninstallUrl, m_confirmUninstallName);
            m_confirmUninstallUrl.clear();
        });
    } else if (m_showStreamWarningPopup) {
        SDL_Rect r = beginModal(620, 250);
        drawText("Many stream addons enabled", r.x + 36, r.y + 30, TEXT_PRIMARY, m_fontLarge);
        drawTextWrapped("You have " + std::to_string(m_addonManager.getEnabledStreamAddonCount()) +
                            " stream addons enabled. With more than 5, finding streams can become slow. "
                            "Disable the ones you don't use in Addons.",
                        r.x + 36, r.y + 78, r.w - 72, TEXT_SECONDARY, m_fontSmall);
        button(r.x + 36, r.y + 180, 266, "OK", PURPLE, m_streamWarningIndex == 0, [this]() { m_showStreamWarningPopup = false; });
        button(r.x + 318, r.y + 180, 266, "Don't show again", PURPLE, m_streamWarningIndex == 1, [this]() {
            m_addonManager.setSuppressStreamAddonWarning(true);
            m_addonManager.saveConfig(CONFIG_FILE);
            m_showStreamWarningPopup = false;
        });
    } else if (m_showClearCacheModal) {
        SDL_Rect r = beginModal(640, 420);
        drawText("Clear storage", r.x + 36, r.y + 26, TEXT_PRIMARY, m_fontLarge);
        drawText("Choose what to delete from the SD card.", r.x + 36, r.y + 66, TEXT_SECONDARY, m_fontSmall);
        struct Row {
            const char* label;
            bool* on;
            uint64_t bytes;
        };
        const Row rows[] = {{"Cached images", &m_clearPosters, m_cachedImgBytes},
                            {"Debug log", &m_clearLogs, m_cachedLogBytes},
                            {"Cached board catalogs", &m_clearHomeCache, m_cachedHomeBytes},
                            {"Library and watch history", &m_clearHistory, m_cachedHistoryBytes}};
        for (int i = 0; i < 4; ++i) {
            const int y = r.y + 100 + i * 54;
            fillRound(r.x + 28, y, r.w - 56, 48, 12, i == m_clearCacheItemIndex ? SURFACE_HI : SURFACE);
            if (*rows[i].on) {
                fillRound(r.x + 44, y + 13, 22, 22, 6, PURPLE);
                drawIcon(Icon::CHECK, r.x + 55, y + 24, 18, TEXT_PRIMARY);
            } else {
                strokeRound(r.x + 44, y + 13, 22, 22, 6, 2, TEXT_FAINT);
            }
            drawText(rows[i].label, r.x + 82, y + 12, TEXT_PRIMARY, m_fontNormal);
            char size[32];
            if (rows[i].bytes >= 1024 * 1024) snprintf(size, sizeof(size), "%.1f MB", rows[i].bytes / 1048576.0);
            else snprintf(size, sizeof(size), "%.1f KB", rows[i].bytes / 1024.0);
            drawText(size, r.x + r.w - 48 - textWidth(size, m_fontSmall), y + 15, TEXT_SECONDARY, m_fontSmall);
            hit(r.x + 28, y, r.w - 56, 48, [this, i, on = rows[i].on]() {
                m_clearCacheItemIndex = i;
                *on = !*on;
            });
        }
        button(r.x + 28, r.y + 344, 284, "B   Cancel", PURPLE, false, [this]() { m_showClearCacheModal = false; });
        button(r.x + 328, r.y + 344, 284, "X   Clear selected", RED, true, [this]() { runCacheCleanup(); });
    }

    std::string busy, message;
    bool error;
    uint32_t age;
    {
        std::lock_guard<std::mutex> lock(m_toastMutex);
        busy = m_addonActionText;
        message = m_toast;
        error = m_toastError;
        age = SDL_GetTicks() - m_toastTime;
    }
    if (m_ytOpening) busy = "Opening video...   B  Cancel";
    if (!busy.empty()) {
        SDL_Rect r = beginModal(520, 170);
        drawSpinner(SCREEN_W / 2, r.y + 62, 20);
        drawTextFit(busy, SCREEN_W / 2, r.y + 112, r.w - 60, TEXT_PRIMARY, m_fontNormal, true);
        return;
    }
    const uint32_t shown = error ? 7000 : 3500;
    if (message.empty() || age > shown) return;
    const int alpha = age > shown - 300 ? (int)(shown - age) * 255 / 300 : 255;
    const int textW = std::min(820, textWidth(message, m_fontNormal));
    const TextEntry* text = textTexture(message, m_fontNormal, 820, true, 3);
    if (!text) return;
    const int w = textW + 78, h = text->h + 24, x = (SCREEN_W - w) / 2, y = SCREEN_H - HINT_H - 16 - h;
    fillRound(x, y, w, h, std::min(24, h / 2), {40, 35, 80, (Uint8)alpha});
    strokeRound(x, y, w, h, std::min(24, h / 2), 1, withAlpha(error ? RED : PURPLE, alpha));
    if (error) drawTextCentered("!", x + 28, y + 11, withAlpha(RED, alpha), m_fontBold);
    else drawIcon(Icon::CHECK, x + 28, y + 24, 22, withAlpha(GREEN, alpha));
    drawTextWrapped(message, x + 48, y + 12, 820, withAlpha(TEXT_PRIMARY, alpha), m_fontNormal, 3 * TTF_FontLineSkip(m_fontNormal));
}

} // namespace ss
