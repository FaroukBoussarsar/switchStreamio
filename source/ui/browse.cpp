// SwitchStream — Home board, Discover, Search and Library
#include "../app.h"
#include "common.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <set>

namespace ss {

// ─── Posters ─────────────────────────────────

void App::drawPosterCard(const MetaItem& item, int px, int py, int pw, bool selected) {
    float x = px, y = py, w = pw, h = pw * 1.5f;
    if (selected) {
        const float grow = 0.03f;
        x -= w * grow;
        y -= h * grow;
        w *= 1 + 2 * grow;
        h *= 1 + 2 * grow;
    }
    const float radius = 10;
    fillRound(x, y, w, h, radius, {255, 255, 255, 18});

    int tw = 0, th = 0;
    SDL_Texture* tex = image(item.poster);
    if (tex) SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
    if (tex && tw > 0 && th > 0) {
        const float aspect = (float)tw / th, cardAspect = w / h;
        if (aspect > 0.85f) { // channel logos and landscape art: show it whole
            const float iw = w - 16, ih = std::min(h - 16, iw / aspect);
            fillRound(x + 8, y + (h - ih) / 2, iw, ih, 6, {255, 255, 255, 255}, tex);
        } else {
            SDL_FRect uv = {0, 0, 1, 1};
            if (aspect > cardAspect) {
                uv.w = cardAspect / aspect;
                uv.x = (1 - uv.w) / 2;
            } else {
                uv.h = aspect / cardAspect;
                uv.y = (1 - uv.h) / 2;
            }
            fillRound(x, y, w, h, radius, {255, 255, 255, 255}, tex, &uv);
        }
    } else {
        drawIcon(item.type == "tv" || item.type == "channel" ? Icon::TV : Icon::FILM, px + pw / 2, py + pw * 3 / 4, 44, {255, 255, 255, 60});
    }

    if (const LibraryItem* saved = m_library.getItem(item.id)) {
        if (saved->progress >= 0.95) {
            fillRound(x + w - 32, y + 8, 24, 24, 12, PURPLE);
            drawIcon(Icon::CHECK, (int)(x + w - 20), (int)y + 20, 16, TEXT_PRIMARY);
        } else if (saved->progress > 0.01) {
            fillRound(x + 8, y + h - 14, w - 16, 6, 3, {0, 0, 0, 170});
            fillRound(x + 8, y + h - 14, std::max(6.0f, (w - 16) * (float)saved->progress), 6, 3, PURPLE);
        }
    }
    if (selected) strokeRound(x - 3, y - 3, w + 6, h + 6, radius + 3, 3, TEXT_PRIMARY);
    drawTextFit(item.name, px + pw / 2, py + pw * 3 / 2 + 10, pw, selected ? TEXT_PRIMARY : TEXT_SECONDARY, m_fontSmall, true);
}

void App::renderGrid(const std::vector<MetaItem>& items, int& index, int x, int y, int w, int h, int cols, int posterW,
                     std::function<void(int)> onOpen, bool wide) {
    const int count = (int)items.size(), cellW = w / cols, cellH = wide ? posterW * 9 / 16 + 68 : posterW * 3 / 2 + 50, pad = 12;
    index = std::max(0, std::min(index, count - 1));
    const int rows = (count + cols - 1) / cols;
    if (m_scroll.free) {
        // Keep the selection on screen after a touch scroll
        const int first = (int)((m_scroll.pos + cellH / 2) / cellH);
        const int row = index / cols, last = first + std::max(0, h / cellH - 1);
        if (row < first) index = std::min(count - 1, first * cols + index % cols);
        else if (row > last) index = last * cols + index % cols;
    }
    m_scroll.reveal((float)(index / cols) * cellH, (float)(index / cols + 1) * cellH, (float)h - pad);
    m_scroll.tick((float)rows * cellH + pad, (float)h);

    setClip(x - 12, y, w + 24, h);
    const int inset = (cellW - posterW) / 2;
    for (int i = std::max(0, (int)(m_scroll.pos / cellH) * cols); i < count; ++i) {
        const int cy = y + pad + (i / cols) * cellH - (int)m_scroll.pos;
        if (cy > y + h) break;
        const int cx = x + (i % cols) * cellW + inset;
        const bool selected = m_zone == Zone::CONTENT && i == index;
        if (wide) drawVideoCard(items[i], cx, cy, posterW, selected);
        else drawPosterCard(items[i], cx, cy, posterW, selected);
        hit(cx, cy, posterW, cellH - 10,
            [this, &index, i, onOpen]() {
                index = i;
                m_zone = Zone::CONTENT;
                onOpen(i);
            },
            [this, &items, i]() {
                if (i < (int)items.size()) toggleLibrary(MetaItem(items[i]));
            });
        if (wide && !items[i].channelId.empty() && items[i].id.rfind("ytv:", 0) == 0) {
            // The line under the title names the channel: tapping it opens the channel
            hit(cx, cy + posterW * 9 / 16 + 26, posterW, 28, [this, item = items[i]]() { openChannel(item); });
        }
    }
    clearClip();
    drawScrollbar(m_scroll, x + w + 14, y + 12, h - 24);
}

// Returns false when the direction leaves the grid
bool App::moveGrid(u64 kDown, int& index, int count, int cols) {
    if (kDown & HidNpadButton_Left) {
        if (count == 0 || index % cols == 0) return false;
        index--;
    }
    if (kDown & HidNpadButton_Up) {
        if (index < cols) return false;
        index -= cols;
    }
    if (kDown & HidNpadButton_Right) {
        if (index % cols < cols - 1 && index + 1 < count) index++;
    }
    if (kDown & HidNpadButton_Down) {
        if (index + cols < count) index += cols;
        else if (index / cols < (count - 1) / cols) index = count - 1;
    }
    return true;
}

void App::renderEmpty(Icon icon, const std::string& title, const std::string& hint) {
    const int cx = (NAV_W + SCREEN_W) / 2;
    drawIcon(icon, cx, 280, 84, {255, 255, 255, 60});
    drawTextCentered(title, cx, 346, TEXT_PRIMARY, m_fontLarge);
    drawTextFit(hint, cx, 390, CONTENT_R - CONTENT_X, TEXT_SECONDARY, m_fontNormal, true);
}

// "2024   1h 52m   ★ 7.8"
void App::drawMetaLine(const MetaItem& item, int x, int y, int maxW) {
    const int right = x + maxW;
    if (!item.runtime.empty()) {
        drawText(item.runtime, x, y, TEXT_PRIMARY, m_fontNormal);
        x += textWidth(item.runtime, m_fontNormal) + 24;
    }
    if (!item.releaseInfo.empty() && x < right - 40) {
        drawTextFit(item.releaseInfo, x, y, right - x, TEXT_PRIMARY, m_fontNormal);
        x += textWidth(item.releaseInfo, m_fontNormal) + 24;
    }
    if (!item.imdbRating.empty() && item.imdbRating != "0" && x < right - 60) {
        drawText(item.imdbRating, x, y, TEXT_PRIMARY, m_fontNormal);
        x += textWidth(item.imdbRating, m_fontNormal) + 8;
        fillRound(x, y + 2, 46, 21, 4, GOLD);
        drawTextCentered("IMDb", x + 23, y + 3, {0, 0, 0, 255}, m_fontSmall);
    }
}

// ─── Home ────────────────────────────────────

static bool isLiveRow(const CatalogRow& row) {
    std::string s = lowerCase(row.addonName + " " + row.catalogName + " " + row.transportUrl);
    if (contains(s, "livetv") || contains(s, "live tv")) return true;
    return (row.type == "tv" || row.type == "channel") && !AddonManager::isTmdbAddon(row.addonName, "", row.transportUrl);
}

static std::string rowGroup(const CatalogRow& row) {
    if (isLiveRow(row)) return "tv";
    if (row.type == "movie" || row.type == "series") return row.type;
    if (row.type == "tv") return "series"; // TMDB calls series "tv"
    return "other";
}

std::string App::rowKey(const CatalogRow& row) {
    return row.transportUrl + "|" + row.type + "|" + row.catalogId + "|" + row.catalogName;
}

const std::vector<CatalogRow>& App::getHomeDisplayCatalogs() {
    const uint32_t now = SDL_GetTicks();
    // Look for new local videos at most once every 5 seconds
    if (now - m_lastLocalScanTime > 5000 || m_lastLocalScanTime == 0) {
        auto scanned = scanLocalVideos();
        bool changed = scanned.size() != m_cachedLocalVideos.size();
        for (size_t i = 0; !changed && i < scanned.size(); i++) changed = scanned[i].id != m_cachedLocalVideos[i].id;
        if (changed) {
            m_cachedLocalVideos = std::move(scanned);
            m_homeDisplayDirty = true;
        }
        m_lastLocalScanTime = now;
    }
    if (!m_homeDisplayDirty.exchange(false)) return m_cachedDisplayCatalogs;

    std::string selected;
    if ((m_homeRowIndex > 0 || m_homeColIndex > 0) && m_homeRowIndex < (int)m_cachedDisplayCatalogs.size()) {
        selected = rowKey(m_cachedDisplayCatalogs[m_homeRowIndex]);
    }

    std::vector<CatalogRow> all;
    {
        std::lock_guard<std::mutex> lock(m_homeMutex);
        all = m_homeCatalogs;
    }

    m_homeTypes.clear();
    for (const char* group : {"movie", "series", "tv", "other"}) {
        for (const auto& row : all) {
            if (!row.items.empty() && rowGroup(row) == group) {
                m_homeTypes.push_back(group);
                break;
            }
        }
    }
    if (std::find(m_homeTypes.begin(), m_homeTypes.end(), m_homeType) == m_homeTypes.end() && !m_loadingHome) m_homeType.clear();

    auto wanted = [this](const std::string& type) { return m_homeType.empty() || type == m_homeType; };
    std::vector<CatalogRow> rows;

    CatalogRow watching;
    watching.catalogName = "Continue Watching";
    watching.watching = true;
    for (const auto& item : m_library.getContinueWatching(15)) {
        if (!wanted(item.type)) continue;
        MetaItem meta;
        meta.id = item.id;
        meta.type = item.type;
        meta.name = item.name;
        meta.poster = item.poster;
        watching.items.push_back(std::move(meta));
    }
    if (!watching.items.empty()) rows.push_back(std::move(watching));

    bool localEnabled = true;
    for (const auto& a : m_addonManager.getAddons()) {
        if (a.manifest.id == "local-media" || a.transportUrl == "local://media") localEnabled = a.enabled;
    }
    if (localEnabled) {
        CatalogRow local;
        local.catalogName = "Local Videos";
        for (const auto& item : m_cachedLocalVideos) {
            if (wanted(item.type)) local.items.push_back(item);
        }
        if (!local.items.empty()) rows.push_back(std::move(local));
    }
    for (auto& row : all) {
        if (!row.items.empty() && wanted(rowGroup(row))) rows.push_back(std::move(row));
    }

    m_cachedDisplayCatalogs = std::move(rows);
    // Rows arrive while the user browses: keep the cursor on the row it was on
    for (int i = 0; !selected.empty() && i < (int)m_cachedDisplayCatalogs.size(); ++i) {
        if (rowKey(m_cachedDisplayCatalogs[i]) == selected) m_homeRowIndex = i;
    }
    return m_cachedDisplayCatalogs;
}

void App::renderHome() {
    const auto& rows = getHomeDisplayCatalogs();

    Filter type;
    type.options = {"All"};
    for (const auto& t : m_homeTypes) {
        type.options.push_back(typeLabel(t));
        if (t == m_homeType) type.selected = (int)type.options.size() - 1;
    }
    type.onSelect = [this](int i) {
        m_homeType = i > 0 && i <= (int)m_homeTypes.size() ? m_homeTypes[i - 1] : "";
        m_homeRowIndex = m_homeColIndex = 0;
        m_homeDisplayDirty = true;
        m_scroll.reset();
        m_rowScroll.clear();
    };
    m_filters.push_back(std::move(type));

    if (rows.empty()) {
        if (m_loadingHome) {
            drawSpinner((NAV_W + SCREEN_W) / 2, 330, 26);
            drawTextCentered("Loading catalogs...", (NAV_W + SCREEN_W) / 2, 380, TEXT_SECONDARY, m_fontNormal);
        } else {
            renderEmpty(Icon::HOME, "Nothing to show yet", "Check your connection, or enable a catalog addon in Addons. Press - to retry.");
        }
        return;
    }

    const int posterW = 132, gap = 16, rowH = 278, viewH = CONTENT_B - CONTENT_Y;
    const int viewW = SCREEN_W - CONTENT_X;
    m_homeRowIndex = std::max(0, std::min(m_homeRowIndex, (int)rows.size() - 1));
    if (m_scroll.free) {
        const int first = (int)((m_scroll.pos + rowH / 2) / rowH);
        m_homeRowIndex = std::min((int)rows.size() - 1, std::max(first, std::min(m_homeRowIndex, first + 1)));
    }
    m_scroll.reveal((float)m_homeRowIndex * rowH, (float)(m_homeRowIndex + 1) * rowH, (float)viewH);
    m_scroll.tick((float)rows.size() * rowH + 8, (float)viewH);

    for (int r = 0; r < (int)rows.size(); ++r) {
        const CatalogRow& row = rows[r];
        const int y = CONTENT_Y + r * rowH - (int)m_scroll.pos;
        if (y + rowH < CONTENT_Y || y > CONTENT_B) continue;
        const bool canOpen = !row.transportUrl.empty(); // "See all" tile after the last poster
        const int cells = (int)row.items.size() + (canOpen ? 1 : 0);
        const bool active = m_zone == Zone::CONTENT && r == m_homeRowIndex;
        if (r == m_homeRowIndex) m_homeColIndex = std::max(0, std::min(m_homeColIndex, cells - 1));

        setClip(NAV_W, CONTENT_Y, SCREEN_W - NAV_W, viewH);
        std::string title = row.catalogName;
        if (canOpen) {
            if (title.empty()) title = row.addonName;
            if (!contains(lowerCase(title), lowerCase(typeLabel(row.type)))) title += " - " + typeLabel(row.type);
        }
        drawTextFit(title, CONTENT_X, y + 2, 640, TEXT_PRIMARY, m_fontBold);
        if (canOpen) {
            const int tx = CONTENT_X + std::min(640, textWidth(title, m_fontBold)) + 14;
            drawTextFit(row.addonName, tx, y + 6, 260, TEXT_FAINT, m_fontSmall);
            drawText("See all", CONTENT_R - 84, y + 6, TEXT_SECONDARY, m_fontSmall);
            drawIcon(Icon::CHEVRON, CONTENT_R - 12, y + 16, 18, TEXT_SECONDARY, -90);
            hit(CONTENT_R - 110, y - 4, 130, 36, [this, r]() {
                if (r < (int)m_cachedDisplayCatalogs.size()) openDiscover(m_cachedDisplayCatalogs[r]);
            });
        }

        Scroller& scroll = m_rowScroll[rowKey(row)];
        const int step = posterW + gap;
        if (scroll.free && r == m_homeRowIndex) {
            const int first = (int)((scroll.pos + step / 2) / step);
            m_homeColIndex = std::min(cells - 1, std::max(first, std::min(m_homeColIndex, first + viewW / step - 1)));
        }
        if (r == m_homeRowIndex) scroll.reveal((float)m_homeColIndex * step, (float)(m_homeColIndex + 1) * step + 24, (float)viewW);
        scroll.tick((float)cells * step + 24, (float)viewW);

        const int py = y + 38;
        for (int c = std::max(0, (int)(scroll.pos / step) - 1); c < cells; ++c) {
            const int x = CONTENT_X + c * step - (int)scroll.pos;
            if (x > SCREEN_W) break;
            const bool selected = active && c == m_homeColIndex;
            if (c == (int)row.items.size()) {
                fillRound(x, py, posterW, posterW * 1.5f, 10, selected ? SURFACE_HI : SURFACE);
                drawIcon(Icon::DISCOVER, x + posterW / 2, py + 80, 36, TEXT_SECONDARY);
                drawTextCentered("See all", x + posterW / 2, py + 108, TEXT_SECONDARY, m_fontNormal);
                if (selected) strokeRound(x - 3, py - 3, posterW + 6, posterW * 1.5f + 6, 13, 3, TEXT_PRIMARY);
                hit(x, py, posterW, posterW * 3 / 2, [this, r]() {
                    if (r < (int)m_cachedDisplayCatalogs.size()) openDiscover(m_cachedDisplayCatalogs[r]);
                });
                continue;
            }
            drawPosterCard(row.items[c], x, py, posterW, selected);
            auto withItem = [this, r, c](bool open) {
                if (r >= (int)m_cachedDisplayCatalogs.size() || c >= (int)m_cachedDisplayCatalogs[r].items.size()) return;
                m_zone = Zone::CONTENT;
                m_homeRowIndex = r;
                m_homeColIndex = c;
                const CatalogRow& tapped = m_cachedDisplayCatalogs[r];
                if (open) openItem(tapped.items[c], tapped.transportUrl, tapped.addonName);
                else if (tapped.watching) clearWatched(MetaItem(tapped.items[c]));
                else toggleLibrary(tapped.items[c]);
            };
            hit(x, py, posterW, posterW * 3 / 2 + 30, [withItem]() { withItem(true); }, [withItem]() { withItem(false); });
        }
        m_rowRects.push_back({NAV_W, py, SCREEN_W - NAV_W, posterW * 3 / 2 + 30});
        m_rowRectIds.push_back(rowKey(row));
    }
    clearClip();
}

// ─── Discover ────────────────────────────────

std::string App::discoverKey(const std::string& url, const std::string& type, const std::string& id) {
    return url + "|" + type + "|" + id;
}

std::string App::catalogSignature() const {
    std::string s;
    for (const auto& a : m_addonManager.getAddons()) {
        if (!a.enabled) continue;
        for (const auto& c : a.manifest.catalogs) s += discoverKey(a.transportUrl, c.type, c.id) + (c.hasRequiredExtras ? "!\n" : "\n");
    }
    return s;
}

// Manifests are refreshed once per run so genres and new catalogs show up without reinstalling an addon
void App::refreshManifests() {
    if (m_manifestRequests++ > 0) return; // the running job picks the new request up
    runTask([this]() {
        int handled;
        do {
            handled = m_manifestRequests;
            const std::string before = catalogSignature();
            if (m_addonManager.refreshManifests([this]() { return m_shuttingDown.load(); })) {
                m_addonManager.saveConfig(CONFIG_FILE);
                if (catalogSignature() != before) m_reloadHome = true;
            }
        } while (!m_manifestRequests.compare_exchange_strong(handled, 0) && !m_shuttingDown);
    });
}

const App::DiscoverCatalog* App::currentDiscoverCatalog() const {
    for (const auto& c : m_discoverCatalogs) {
        if (discoverKey(c.transportUrl, c.type, c.id) == m_discoverKey) return &c;
    }
    return nullptr;
}

void App::syncDiscoverCatalogs() {
    const int revision = m_addonManager.revision();
    if (revision != m_discoverRevision) {
        m_discoverRevision = revision;
        m_discoverCatalogs.clear();
        for (const auto& a : m_addonManager.getAddons()) {
            if (!a.enabled) continue;
            for (const auto& c : a.manifest.catalogs) {
                if (!c.requiresOnly("genre")) continue; // search-only catalogs and the like
                DiscoverCatalog d;
                d.genreRequired = !c.requiredExtras.empty();
                if (d.genreRequired && c.genres.empty()) continue;
                d.addonName = a.manifest.name;
                d.transportUrl = a.transportUrl;
                d.type = c.type;
                d.id = c.id;
                d.name = c.name.empty() ? a.manifest.name : c.name;
                d.genres = c.genres;
                d.pageable = c.supports("skip");
                m_discoverCatalogs.push_back(std::move(d));
            }
        }
        std::stable_sort(m_discoverCatalogs.begin(), m_discoverCatalogs.end(), [](const DiscoverCatalog& a, const DiscoverCatalog& b) {
            return typeRank(a.type) != typeRank(b.type) ? typeRank(a.type) < typeRank(b.type)
                                                        : typeRank(a.type) == 4 && a.type < b.type;
        });
    }
    if (m_discoverCatalogs.empty() || currentDiscoverCatalog()) return;

    const DiscoverCatalog* pick = &m_discoverCatalogs[0];
    for (const auto& c : m_discoverCatalogs) {
        if (c.type == m_discoverType) {
            pick = &c;
            break;
        }
    }
    m_discoverType = pick->type;
    m_discoverKey = discoverKey(pick->transportUrl, pick->type, pick->id);
    m_discoverGenre = pick->genreRequired ? pick->genres[0] : "";
    loadDiscover(false);
}

void App::loadDiscover(bool nextPage) {
    const DiscoverCatalog* catalog = currentDiscoverCatalog();
    if (!catalog) return;
    if (!nextPage) {
        m_discoverGen++;
        m_discoverItems.clear();
        m_discoverIndex = 0;
        m_discoverEnd = false;
        m_scroll.reset();
    }
    m_discoverFailed = false;
    m_discoverLoading = true;
    const int gen = m_discoverGen, skip = (int)m_discoverItems.size();
    runTask([this, gen, skip, c = *catalog, genre = m_discoverGenre]() {
        CatalogResponse response;
        DiscoverPage page;
        page.gen = gen;
        page.ok = m_addonManager.fetchCatalogPage(c.transportUrl, c.type, c.id, genre, skip, response);
        page.items = std::move(response.metas);
        std::lock_guard<std::mutex> lock(m_discoverMutex);
        m_discoverPages.push_back(std::move(page));
    });
}

void App::openDiscover(const CatalogRow& row) {
    const std::string key = discoverKey(row.transportUrl, row.type, row.catalogId), type = row.type;
    goTo(Screen::DISCOVER);
    m_discoverKey = key;
    m_discoverType = type;
    m_discoverGenre.clear();
    m_discoverRevision = -1;
    syncDiscoverCatalogs();
    if (m_discoverKey == key) loadDiscover(false);
}

void App::renderDiscoverPreview(const MetaItem& item) {
    const int x = 940, y = CONTENT_Y + 12, w = CONTENT_R - x + 8, h = CONTENT_B - y - 12;
    fillRound(x, y, w, h, 16, SURFACE);

    int ty = y + 20;
    SDL_Texture* art = image(item.background.empty() ? item.poster : item.background, 640);
    if (art) {
        int tw = 1, th = 1;
        SDL_QueryTexture(art, nullptr, nullptr, &tw, &th);
        const float ih = 178, aspect = (float)tw / th, box = w / ih;
        SDL_FRect uv = {0, 0, 1, 1};
        if (aspect > box) {
            uv.w = box / aspect;
            uv.x = (1 - uv.w) / 2;
        } else {
            uv.h = aspect / box;
            uv.y = (1 - uv.h) * 0.25f;
        }
        fillRound(x, y, w, ih, 16, {255, 255, 255, 255}, art, &uv);
        ty = y + (int)ih + 16;
    }
    const int tx = x + 20, tw = w - 40;
    ty += drawTextWrapped(item.name, tx, ty, tw, TEXT_PRIMARY, m_fontLarge, 2 * TTF_FontLineSkip(m_fontLarge)) + 8;
    if (!item.runtime.empty() || !item.releaseInfo.empty() || !item.imdbRating.empty()) {
        drawMetaLine(item, tx, ty, tw);
        ty += 36;
    }
    if (!item.genres.empty()) {
        std::string genres;
        for (size_t i = 0; i < item.genres.size() && i < 4; ++i) genres += (i ? ", " : "") + item.genres[i];
        drawTextFit(genres, tx, ty, tw, TEXT_SECONDARY, m_fontSmall);
        ty += 32;
    }
    const int buttonY = y + h - 62;
    drawTextWrapped(item.description, tx, ty, tw, TEXT_SECONDARY, m_fontSmall, buttonY - ty - 10);

    const LibraryItem* saved = m_library.getItem(item.id);
    const bool inLibrary = saved && saved->bookmarked;
    fillRound(tx, buttonY, tw, 44, 22, SURFACE_HI);
    const char* label = inLibrary ? "In your library" : "Add to library";
    const int lw = textWidth(label, m_fontNormal);
    drawIcon(inLibrary ? Icon::CHECK : Icon::PLUS, tx + tw / 2 - lw / 2 - 14, buttonY + 22, 22, inLibrary ? GREEN : TEXT_PRIMARY);
    drawText(label, tx + tw / 2 - lw / 2 + 6, buttonY + 10, TEXT_PRIMARY, m_fontNormal);
    hit(tx, buttonY, tw, 44, [this]() {
        if (m_discoverIndex < (int)m_discoverItems.size()) toggleLibrary(m_discoverItems[m_discoverIndex]);
    });
}

void App::renderDiscover() {
    syncDiscoverCatalogs();
    const DiscoverCatalog* current = currentDiscoverCatalog();
    if (!current) {
        renderEmpty(Icon::DISCOVER, "No catalogs available", "Enable or install an addon that provides catalogs, such as Cinemeta.");
        return;
    }

    {
        std::vector<DiscoverPage> pages;
        {
            std::lock_guard<std::mutex> lock(m_discoverMutex);
            pages.swap(m_discoverPages);
        }
        for (auto& page : pages) {
            if (page.gen != m_discoverGen) continue;
            m_discoverLoading = false;
            m_discoverFailed = !page.ok;
            if (!page.ok) continue;
            // Addons that ignore "skip" send the first page again
            std::set<std::string> known;
            for (const auto& item : m_discoverItems) known.insert(item.id);
            size_t before = m_discoverItems.size();
            for (auto& item : page.items) {
                if (known.insert(item.id).second) m_discoverItems.push_back(std::move(item));
            }
            m_discoverEnd = !current->pageable || m_discoverItems.size() == before;
        }
    }

    // Type / catalog / genre
    auto types = std::make_shared<std::vector<std::string>>();
    auto keys = std::make_shared<std::vector<std::string>>();
    Filter type, catalog, genre;
    std::set<std::string> names, repeated;
    for (const auto& c : m_discoverCatalogs) {
        if (c.type == m_discoverType && !names.insert(c.name).second) repeated.insert(c.name);
    }
    for (const auto& c : m_discoverCatalogs) {
        if (std::find(types->begin(), types->end(), c.type) == types->end()) {
            if (c.type == m_discoverType) type.selected = (int)types->size();
            types->push_back(c.type);
            type.options.push_back(typeLabel(c.type));
        }
        if (c.type != m_discoverType) continue;
        std::string key = discoverKey(c.transportUrl, c.type, c.id);
        if (key == m_discoverKey) catalog.selected = (int)keys->size();
        keys->push_back(key);
        catalog.options.push_back(repeated.count(c.name) ? c.name + " (" + c.addonName + ")" : c.name);
    }
    type.onSelect = [this, types](int i) {
        if ((*types)[i] == m_discoverType) return;
        m_discoverType = (*types)[i];
        m_discoverKey.clear(); // syncDiscoverCatalogs picks the first catalog of the type
    };
    catalog.onSelect = [this, keys](int i) {
        m_discoverKey = (*keys)[i];
        const DiscoverCatalog* c = currentDiscoverCatalog();
        m_discoverGenre = c && c->genreRequired ? c->genres[0] : "";
        loadDiscover(false);
    };
    m_filters.push_back(std::move(type));
    m_filters.push_back(std::move(catalog));
    if (!current->genres.empty()) {
        const int offset = current->genreRequired ? 0 : 1;
        if (offset) genre.options.push_back("All genres");
        for (const auto& g : current->genres) {
            if (g == m_discoverGenre) genre.selected = (int)genre.options.size();
            genre.options.push_back(g);
        }
        genre.onSelect = [this, offset](int i) {
            const DiscoverCatalog* c = currentDiscoverCatalog();
            if (!c || i - offset >= (int)c->genres.size()) return;
            m_discoverGenre = i < offset ? "" : c->genres[i - offset];
            loadDiscover(false);
        };
        m_filters.push_back(std::move(genre));
    }

    const int gridW = 812, gridH = CONTENT_B - CONTENT_Y, cols = 5;
    if (m_discoverItems.empty()) {
        if (m_discoverLoading) {
            drawSpinner((NAV_W + SCREEN_W) / 2, 340, 26);
        } else if (m_discoverFailed) {
            renderEmpty(Icon::DISCOVER, "This catalog didn't load", current->addonName + " did not answer. Press A to try again.");
            hit(CONTENT_X, CONTENT_Y, CONTENT_R - CONTENT_X, gridH, [this]() { loadDiscover(false); });
        } else {
            renderEmpty(Icon::DISCOVER, "No titles here", "Try another genre or catalog.");
        }
        return;
    }
    renderGrid(m_discoverItems, m_discoverIndex, CONTENT_X - 6, CONTENT_Y, gridW, gridH, cols, 142, [this](int i) {
        if (i >= (int)m_discoverItems.size()) return;
        const DiscoverCatalog* c = currentDiscoverCatalog();
        openItem(m_discoverItems[i], c ? c->transportUrl : "", c ? c->addonName : "");
    });
    renderDiscoverPreview(m_discoverItems[m_discoverIndex]);
    if (m_discoverLoading) drawSpinner(CONTENT_X + gridW / 2, CONTENT_B - 26, 12);

    const bool nearEnd = m_discoverIndex + 2 * cols >= (int)m_discoverItems.size() || m_scroll.pos > m_scroll.maxPos - gridH / 2;
    if (nearEnd && !m_discoverEnd && !m_discoverLoading && !m_discoverFailed) loadDiscover(true);
}

// ─── Search ──────────────────────────────────

void App::loadQueries(const char* file, std::vector<std::string>& history) {
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line) && history.size() < 8) {
        if (!line.empty()) history.push_back(line);
    }
}

void App::rememberQuery(const char* file, std::vector<std::string>& history, const std::string& query) {
    const std::string text = query; // may be an element of `history`
    history.erase(std::remove(history.begin(), history.end(), text), history.end());
    history.insert(history.begin(), text);
    if (history.size() > 8) history.resize(8);
    std::ofstream out(file, std::ios::trunc);
    for (const auto& q : history) out << q << '\n';
}

void App::loadSearchHistory() { loadQueries(SEARCH_FILE, m_searchHistory); }

void App::promptSearch() {
    std::string query;
    const bool typed = openSwkbd(query, "Search movies, series and channels", m_searchQuery);
    size_t begin = query.find_first_not_of(" \t"), end = query.find_last_not_of(" \t");
    query = begin == std::string::npos ? "" : query.substr(begin, end - begin + 1);
    if (typed && (query.rfind("stremio://", 0) == 0 || contains(query, "/manifest.json"))) {
        // An addon link typed in the search box installs the addon, as in Stremio
        goTo(Screen::ADDONS);
        installAddonAsync(AddonManager::normalizeAddonUrl(query), "addon");
    } else if (typed && !query.empty()) performSearch(query);
    else if (!m_searchHistory.empty() || !m_searchQuery.empty()) goTo(Screen::SEARCH); // recent searches
}

void App::performSearch(const std::string& query) {
    rememberQuery(SEARCH_FILE, m_searchHistory, query);
    m_searchQuery = query;
    m_searchType.clear();
    m_searchIndex = 0;
    goTo(Screen::SEARCH);
    m_scroll.reset();

    const int gen = ++m_searchGen;
    {
        std::lock_guard<std::mutex> lock(m_searchMutex);
        m_searchResults.clear();
        for (const auto& item : m_cachedLocalVideos) {
            if (!AddonManager::itemMatchesQuery(item.name, query)) continue;
            m_searchResults.push_back(item);
            m_searchResults.back().addonName = "Local Media";
        }
        m_searchDirty = true;
        m_loadingSearch = true;
    }

    runTask([this, query, gen]() {
        m_addonManager.search(query, [this, gen](std::vector<MetaItem>&& found) {
            auto imdb = [](const MetaItem& m) { return m.id.rfind("tt", 0) == 0 ? m.id : m.imdb_id; };
            std::lock_guard<std::mutex> lock(m_searchMutex);
            if (gen != m_searchGen) return; // a newer search replaced this one
            for (auto& item : found) {
                const std::string name = lowerCase(item.name), id = imdb(item);
                const int year = yearOf(item.releaseInfo);
                auto same = std::find_if(m_searchResults.begin(), m_searchResults.end(), [&](const MetaItem& m) {
                    if (m.type != item.type) return false;
                    if (m.id == item.id) return true;
                    const std::string other = imdb(m);
                    if (!id.empty() && !other.empty()) return id == other;
                    return year > 0 && year == yearOf(m.releaseInfo) && lowerCase(m.name) == name;
                });
                if (same == m_searchResults.end()) {
                    m_searchResults.push_back(std::move(item));
                    continue;
                }
                if (same->poster.empty()) same->poster = item.poster;
                if (same->background.empty()) same->background = item.background;
                if (same->description.empty()) same->description = item.description;
                if (same->imdbRating.empty()) same->imdbRating = item.imdbRating;
                if (same->releaseInfo.empty()) same->releaseInfo = item.releaseInfo;
            }
            m_searchDirty = true;
        });
        std::lock_guard<std::mutex> lock(m_searchMutex);
        if (gen == m_searchGen) m_loadingSearch = false;
    });
}

// Lower-case words separated by single spaces, without ASCII punctuation
static std::string searchKey(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (c >= 0x80 || isalnum(c)) out += (char)tolower(c);
        else if (c != '\'' && !out.empty() && out.back() != ' ') out += ' ';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

static int relevance(const std::string& title, const std::string& query) {
    const std::string t = searchKey(title);
    if (t == query) return 5;
    if (t.rfind(query + " ", 0) == 0) return 4;
    if (contains(" " + t + " ", " " + query + " ")) return 3;
    if (contains(t, query)) return 2;
    size_t start = 0;
    while (start < query.size()) { // every word somewhere
        size_t end = std::min(query.find(' ', start), query.size());
        if (!contains(t, query.substr(start, end - start))) return 0;
        start = end + 1;
    }
    return 1;
}

void App::rebuildSearchView() {
    std::string selected;
    if (m_searchIndex > 0 && m_searchIndex < (int)m_searchView.size()) selected = m_searchView[m_searchIndex].id;
    {
        std::lock_guard<std::mutex> lock(m_searchMutex);
        m_searchDirty = false;
        m_searchView = m_searchResults;
    }
    m_searchTypes.clear();
    for (const auto& item : m_searchView) {
        if (std::find(m_searchTypes.begin(), m_searchTypes.end(), item.type) == m_searchTypes.end()) m_searchTypes.push_back(item.type);
    }
    std::stable_sort(m_searchTypes.begin(), m_searchTypes.end(),
                     [](const std::string& a, const std::string& b) { return typeRank(a) < typeRank(b); });

    struct Ranked {
        int score, year, index;
        double rating;
        std::string name;
    };
    const std::string query = searchKey(m_searchQuery);
    std::vector<Ranked> order;
    for (int i = 0; i < (int)m_searchView.size(); ++i) {
        const MetaItem& m = m_searchView[i];
        if (!m_searchType.empty() && m.type != m_searchType) continue;
        order.push_back({query.empty() ? 0 : relevance(m.name, query), yearOf(m.releaseInfo), i, atof(m.imdbRating.c_str()), lowerCase(m.name)});
    }
    std::stable_sort(order.begin(), order.end(), [this](const Ranked& a, const Ranked& b) {
        if (m_searchSort == 1 && a.year != b.year) return a.year > b.year;
        if (m_searchSort == 2 && a.rating != b.rating) return a.rating > b.rating;
        if (m_searchSort == 3) return a.name < b.name;
        return a.score > b.score;
    });
    std::vector<MetaItem> sorted;
    sorted.reserve(order.size());
    for (const Ranked& r : order) sorted.push_back(std::move(m_searchView[r.index]));
    m_searchView = std::move(sorted);

    for (int i = 0; !selected.empty() && i < (int)m_searchView.size(); ++i) {
        if (m_searchView[i].id == selected) m_searchIndex = i;
    }
}

void App::renderSearch() {
    if (m_searchQuery.empty()) {
        if (m_searchHistory.empty()) {
            renderEmpty(Icon::SEARCH, "Search every addon at once", "Press Y to type a title.");
            return;
        }
        m_searchHistoryIndex = std::max(0, std::min(m_searchHistoryIndex, (int)m_searchHistory.size() - 1));
        drawText("Recent searches", CONTENT_X, FILTER_Y + 10, TEXT_SECONDARY, m_fontBold);
        for (int i = 0; i < (int)m_searchHistory.size(); ++i) {
            const int y = CONTENT_Y + i * 58;
            const bool selected = m_zone == Zone::CONTENT && i == m_searchHistoryIndex;
            fillRound(CONTENT_X, y, 720, 50, 12, selected ? SURFACE_HI : SURFACE);
            if (selected) strokeRound(CONTENT_X - 2, y - 2, 724, 54, 14, 2, TEXT_PRIMARY);
            drawIcon(Icon::CLOCK, CONTENT_X + 30, y + 25, 24, TEXT_SECONDARY);
            drawTextFit(m_searchHistory[i], CONTENT_X + 58, y + 13, 640, TEXT_PRIMARY, m_fontNormal);
            hit(CONTENT_X, y, 720, 50, [this, i]() {
                if (i < (int)m_searchHistory.size()) performSearch(std::string(m_searchHistory[i]));
            });
        }
        return;
    }

    bool dirty;
    {
        std::lock_guard<std::mutex> lock(m_searchMutex);
        dirty = m_searchDirty;
    }
    if (dirty) rebuildSearchView();

    Filter type, sort, recent;
    type.options = {"All types"};
    for (const auto& t : m_searchTypes) {
        if (t == m_searchType) type.selected = (int)type.options.size();
        type.options.push_back(typeLabel(t));
    }
    auto resort = [this]() {
        m_searchIndex = 0;
        m_scroll.reset();
        rebuildSearchView();
    };
    type.onSelect = [this, resort](int i) {
        m_searchType = i > 0 && i <= (int)m_searchTypes.size() ? m_searchTypes[i - 1] : "";
        resort();
    };
    sort.options = {"Most relevant", "Newest first", "Best rated", "A to Z"};
    sort.selected = m_searchSort;
    sort.onSelect = [this, resort](int i) {
        m_searchSort = i;
        resort();
    };
    recent.label = "Recent searches";
    recent.options = m_searchHistory;
    recent.selected = -1;
    recent.onSelect = [this](int i) {
        if (i < (int)m_searchHistory.size()) performSearch(std::string(m_searchHistory[i]));
    };
    m_filters.push_back(std::move(type));
    m_filters.push_back(std::move(sort));
    if (!recent.options.empty()) m_filters.push_back(std::move(recent));

    const bool loading = m_loadingSearch;
    std::string status = std::to_string(m_searchView.size()) + (m_searchView.size() == 1 ? " result" : " results");
    if (loading) status = "Searching addons... " + status;
    drawText(status, CONTENT_R - textWidth(status, m_fontSmall), FILTER_Y + 11, TEXT_SECONDARY, m_fontSmall);

    if (m_searchView.empty()) {
        if (loading) drawSpinner((NAV_W + SCREEN_W) / 2, 340, 26);
        else renderEmpty(Icon::SEARCH, "No results for \"" + m_searchQuery + "\"", "Check the spelling, or install an addon that covers it.");
        return;
    }
    renderGrid(m_searchView, m_searchIndex, CONTENT_X - 8, CONTENT_Y, CONTENT_R - CONTENT_X + 8, CONTENT_B - CONTENT_Y, 7, 142, [this](int i) {
        if (i < (int)m_searchView.size()) openItem(m_searchView[i], "", m_searchView[i].addonName);
    });
}

// ─── Library ─────────────────────────────────

void App::rebuildLibraryView() {
    m_libraryDirty = false;
    std::vector<LibraryItem> items = m_library.getRecentlyWatched(100000); // everything, most recent first
    m_libraryView.clear();
    m_libraryTypes.clear();
    items.erase(std::remove_if(items.begin(), items.end(), [this](const LibraryItem& item) {
        return (m_libraryScope == 1 && !item.bookmarked) || (m_libraryScope == 2 && item.progress <= 0) ||
               (!item.bookmarked && item.progress <= 0); // removed from the library and never played
    }), items.end());
    for (const auto& item : items) {
        if (std::find(m_libraryTypes.begin(), m_libraryTypes.end(), item.type) == m_libraryTypes.end()) m_libraryTypes.push_back(item.type);
    }
    std::stable_sort(m_libraryTypes.begin(), m_libraryTypes.end(),
                     [](const std::string& a, const std::string& b) { return typeRank(a) < typeRank(b); });
    if (std::find(m_libraryTypes.begin(), m_libraryTypes.end(), m_libraryType) == m_libraryTypes.end()) m_libraryType.clear();
    if (m_librarySort == 1) {
        std::stable_sort(items.begin(), items.end(),
                         [](const LibraryItem& a, const LibraryItem& b) { return lowerCase(a.name) < lowerCase(b.name); });
    }
    for (const auto& item : items) {
        if (!m_libraryType.empty() && item.type != m_libraryType) continue;
        MetaItem meta;
        meta.id = item.id;
        meta.type = item.type;
        meta.name = item.name;
        meta.poster = item.poster;
        m_libraryView.push_back(std::move(meta));
    }
}

void App::renderLibrary() {
    if (m_libraryDirty) rebuildLibraryView();

    Filter scope, type, sort;
    auto changed = [this]() {
        m_libraryIndex = 0;
        m_libraryDirty = true;
        m_scroll.reset();
    };
    scope.options = {"Everything", "My library", "Watched"};
    scope.selected = m_libraryScope;
    scope.onSelect = [this, changed](int i) {
        m_libraryScope = i;
        changed();
    };
    type.options = {"All types"};
    for (const auto& t : m_libraryTypes) {
        if (t == m_libraryType) type.selected = (int)type.options.size();
        type.options.push_back(typeLabel(t));
    }
    type.onSelect = [this, changed](int i) {
        m_libraryType = i > 0 && i <= (int)m_libraryTypes.size() ? m_libraryTypes[i - 1] : "";
        changed();
    };
    sort.options = {"Last watched", "A to Z"};
    sort.selected = m_librarySort;
    sort.onSelect = [this, changed](int i) {
        m_librarySort = i;
        changed();
    };
    m_filters.push_back(std::move(scope));
    m_filters.push_back(std::move(type));
    m_filters.push_back(std::move(sort));

    if (m_libraryView.empty()) {
        renderEmpty(Icon::LIBRARY, "Nothing here yet", "Press X on any title to add it to your library.");
        return;
    }
    renderGrid(m_libraryView, m_libraryIndex, CONTENT_X - 8, CONTENT_Y, CONTENT_R - CONTENT_X + 8, CONTENT_B - CONTENT_Y, 7, 142, [this](int i) {
        if (i < (int)m_libraryView.size()) openItem(m_libraryView[i], "", "");
    });
}

// ─── D-pad inside the content area ───────────

void App::inputContent(u64 kDown) {
    const bool left = kDown & HidNpadButton_Left, right = kDown & HidNpadButton_Right;
    const bool up = kDown & HidNpadButton_Up, down = kDown & HidNpadButton_Down;
    const bool a = kDown & HidNpadButton_A, x = kDown & HidNpadButton_X;
    auto leave = [&]() { m_zone = left || m_filters.empty() ? Zone::NAV : Zone::FILTERS; };

    auto list = [&](int& index, int count) {
        if (left || (up && index == 0)) leave();
        else if (up) index--;
        else if (down) index = std::min(count - 1, index + 1);
    };

    switch (m_screen) {
    case Screen::HOME: {
        const auto& rows = m_cachedDisplayCatalogs;
        if (rows.empty()) {
            if (left || up) leave();
            return;
        }
        m_homeRowIndex = std::min(m_homeRowIndex, (int)rows.size() - 1);
        const CatalogRow& row = rows[m_homeRowIndex];
        const int cells = (int)row.items.size() + (row.transportUrl.empty() ? 0 : 1);
        if ((left && m_homeColIndex == 0) || (up && m_homeRowIndex == 0)) leave();
        else if (left) m_homeColIndex--;
        else if (right) m_homeColIndex = std::min(cells - 1, m_homeColIndex + 1);
        else if ((up || down) && m_homeRowIndex + (down ? 1 : -1) < (int)rows.size()) {
            // Land on the poster right above / below
            const int step = 148, onScreen = m_homeColIndex * step - (int)m_rowScroll[rowKey(row)].target;
            m_homeRowIndex += down ? 1 : -1;
            m_homeColIndex = (int)std::lround((onScreen + m_rowScroll[rowKey(rows[m_homeRowIndex])].target) / step);
        } else if ((a || x) && m_homeColIndex < (int)row.items.size()) {
            if (a) openItem(row.items[m_homeColIndex], row.transportUrl, row.addonName);
            else toggleLibrary(row.items[m_homeColIndex]);
        } else if (a && !row.transportUrl.empty()) {
            openDiscover(row);
        }
        break;
    }
    case Screen::DISCOVER:
        if (!moveGrid(kDown, m_discoverIndex, (int)m_discoverItems.size(), 5)) leave();
        if (a && m_discoverFailed) loadDiscover(!m_discoverItems.empty());
        else if (m_discoverIndex < (int)m_discoverItems.size()) {
            const DiscoverCatalog* c = currentDiscoverCatalog();
            if (a) openItem(m_discoverItems[m_discoverIndex], c ? c->transportUrl : "", c ? c->addonName : "");
            if (x) toggleLibrary(m_discoverItems[m_discoverIndex]);
        }
        break;
    case Screen::SEARCH:
        if (m_searchQuery.empty()) {
            list(m_searchHistoryIndex, (int)m_searchHistory.size());
            if (m_searchHistoryIndex < 0 || m_searchHistoryIndex >= (int)m_searchHistory.size()) break;
            if (a) performSearch(std::string(m_searchHistory[m_searchHistoryIndex]));
            else if (x) {
                m_searchHistory.erase(m_searchHistory.begin() + m_searchHistoryIndex);
                std::ofstream out(SEARCH_FILE, std::ios::trunc);
                for (const auto& q : m_searchHistory) out << q << '\n';
            }
            break;
        }
        if (!moveGrid(kDown, m_searchIndex, (int)m_searchView.size(), 7)) leave();
        if (m_searchIndex >= (int)m_searchView.size()) break;
        if (a) openItem(m_searchView[m_searchIndex], "", m_searchView[m_searchIndex].addonName);
        if (x) toggleLibrary(m_searchView[m_searchIndex]);
        break;
    case Screen::YOUTUBE:
        if (!moveGrid(kDown, m_yt.index, (int)m_yt.items.size(), 4)) leave();
        if (a && !m_yt.error.empty()) loadYouTube(!m_yt.items.empty());
        else if (m_yt.index < (int)m_yt.items.size()) {
            const MetaItem item = m_yt.items[m_yt.index]; // copy: these change the list
            if (a) openItem(item, "", "YouTube");
            else if (x) toggleLibrary(item);
        }
        break;
    case Screen::LIBRARY:
        if (!moveGrid(kDown, m_libraryIndex, (int)m_libraryView.size(), 7)) leave();
        if (m_libraryIndex >= (int)m_libraryView.size()) break;
        if (a) openItem(m_libraryView[m_libraryIndex], "", "");
        if (x) toggleLibrary(m_libraryView[m_libraryIndex]);
        break;
    case Screen::ADDONS:
        list(m_addonIndex, (int)m_addonView.size());
        if (a) activateAddon(m_addonIndex);
        if (x) confirmUninstall(m_addonIndex);
        break;
    case Screen::SETTINGS: {
        auto settings = buildSettings();
        list(m_settingsIndex, (int)settings.size());
        if (a && m_settingsIndex < (int)settings.size()) settings[m_settingsIndex].action();
        break;
    }
    default: break;
    }
}

} // namespace ss
