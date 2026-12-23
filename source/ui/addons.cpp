// SwitchStream — Addons and Settings
#include "../app.h"
#include "../net/youtube.h"
#include "common.h"
#include <algorithm>
#include <fstream>

namespace ss {

// Suggestions shown in the Community tab. Anything else can be added by URL.
struct CommunityAddon {
    std::string name;
    std::string description;
    std::string url;
    std::vector<std::string> provides = {"stream"};
};

static const std::vector<CommunityAddon> COMMUNITY_ADDONS = {
    // --- Catalog & Streaming Addons (provide home content & streams) ---
    {"Cinemeta", "The official addon for movie and series catalogs & search.", "https://v3-cinemeta.strem.io/manifest.json", {"catalog"}},
    {"yastream", "Asian dramas, series & movies catalog with direct HTTP streaming.", "https://yastream-dev.tamthai.de/eyJjYXRhbG9ncyI6W10sImNhdGFsb2ciOlsia2lzc2toIiwib25ldG91Y2h0diJdLCJzdHJlYW0iOlsia2lzc2toIiwib25ldG91Y2h0diIsIm1rdmRyYW1hIiwiaWRyYW1hIiwia2twaGltIiwib3BoaW0iXSwibnNmdyI6ZmFsc2UsImluZm8iOmZhbHNlLCJwb3N0ZXIiOiJ4cmRiIiwibWZwVXJsIjoiIiwidGJLZXkiOiIiLCJtZnBQYXNzIjoiIn0=/manifest.json", {"catalog", "stream"}},
    {"K-Drama Crush", "Asian and Korean drama catalog (curated feeds & latest titles).", "https://83e20802dcf1-kdramacrush.baby-beamup.club/manifest.json", {"catalog"}},
    {"Streaming Catalogs", "Trending movies & series from Netflix, HBO Max, Disney+, Prime Video, Apple TV+.", "https://7a82163c306e-stremio-netflix-catalog-addon.baby-beamup.club/manifest.json", {"catalog"}},
    {"Dramayo", "Asian dramas, anime, series and movies catalog & streaming access.", "https://dramayo.stream/manifest.json", {"catalog", "stream"}},
    {"IndiaStreams", "Trending movies and shows from Indian platforms (Tamil, Hindi, Telugu).", "https://indiastreams.rdata.in/manifest.json", {"catalog", "stream"}},
    {"Indian Regional Catalog", "Indian regional movies catalog by language (Tamil, Telugu, Hindi, Malayalam).", "https://83e20802dcf1-indian-streams.baby-beamup.club/manifest.json", {"catalog"}},
    {"Indian Live TV", "Watch 250+ Indian Live TV channels from Zee5, SonyLIV, and MX Player.", "https://stremio-indian-livetv-1-nsw.vercel.app/manifest.json", {"catalog", "stream"}},
    {"TMDB Collections", "Movie collections and sagas grouped by franchise.", "https://61ab9c85a149-tmdb-collections.baby-beamup.club/manifest.json", {"catalog"}},
    {"AnimeStream", "Anime streaming catalog and metadata provider.", "https://animestream-addon.keypop3750.workers.dev/manifest.json", {"catalog", "stream"}},

    // --- Stream Scrapers & Providers (provide playable stream links) ---
    {"WebStreamrMBG", "HTTP streams for movies & series from web providers (VidSrc, MovieBox, etc.).", "https://87d6a6ef6b58-webstreamrmbg.baby-beamup.club/manifest.json"},
    {"TorrentsDB", "Multi-tracker torrent search supporting Indian (1TamilMV, TamilBlasters) & global sources.", "https://torrentsdb.com/manifest.json"},
    {"Torrentio", "Torrent streams from YTS, RARBG, 1337x, ThePirateBay, KickassTorrents, etc.", "https://torrentio.strem.fun/manifest.json"},
    {"Filtorrent", "Curated & shaped Torrentio + TorrentsDB streams with resolution filtering.", "https://ce8c71dcef3b-filtorrent.baby-beamup.club/manifest.json"},
    {"ThePirateBay+", "ThePirateBay+ torrent streams provider.", "https://thepiratebay-plus.strem.fun/manifest.json"},
    {"InMax", "Indian and regional movies & series streams from TamilMV / TamilBlasters.", "https://inmax-tmv.onrender.com/manifest.json"},
    {"MovieBox", "HTTP streams for movies and series.", "https://moviebox-cfa7.onrender.com/manifest.json"},
    {"Flix Streams", "HTTP streams from multiple web sources.", "https://flixnest.app/flix-streams/manifest.json"},
    {"KnightCrawler", "Alternative torrent and debrid stream search.", "https://knightcrawler.elfhosted.com/manifest.json"},
    {"YouTube", "Watch YouTube content directly.", "https://youtube-v2.strem.fun/manifest.json", {"catalog", "stream"}},

    // --- Utility Addons ---
    {"OpenSubtitles v3", "Subtitles in 50+ languages.", "https://opensubtitles-v3.strem.io/manifest.json", {"subtitles"}}
};

// ─── Addon jobs ──────────────────────────────

bool App::addonBusy() {
    std::lock_guard<std::mutex> lock(m_toastMutex);
    return !m_addonActionText.empty();
}

void App::setAddonAction(const std::string& text) {
    std::lock_guard<std::mutex> lock(m_toastMutex);
    m_addonActionText = text;
}

// Runs one addon change at a time behind a "busy" dialog. The job returns whether anything changed.
void App::addonJob(const std::string& text, std::function<bool()> job) {
    if (addonBusy()) return;
    if (m_installThread.joinable()) m_installThread.join();
    setAddonAction(text);
    m_installThread = std::thread([this, job = std::move(job)]() {
        if (job()) {
            m_addonManager.saveConfig(CONFIG_FILE);
            m_reloadHome = true;
        }
        setAddonAction("");
    });
}

void App::installAddonAsync(const std::string& url, const std::string& name) {
    addonJob("Installing " + name + "...", [this, url]() {
        std::string error, installed;
        if (!m_addonManager.installAddon(url, &error, &installed)) {
            toast(error.empty() ? "The addon could not be installed" : error, true);
            return false;
        }
        toast(installed + " installed");
        return true;
    });
}

void App::uninstallAddonAsync(const std::string& url, const std::string& name) {
    addonJob("Uninstalling " + name + "...", [this, url, name]() {
        m_addonManager.removeAddon(url);
        toast(name + " uninstalled");
        return true;
    });
}

void App::toggleAddonAsync(const std::string& url, const std::string& name, bool enable) {
    addonJob((enable ? "Enabling " : "Disabling ") + name + "...", [this, url, name, enable]() {
        m_addonManager.setAddonEnabled(url, enable);
        if (enable) m_addonManager.refreshManifests([this]() { return m_shuttingDown.load(); });
        toast(name + (enable ? " enabled" : " disabled"));
        return true;
    });
}

void App::promptAddAddon() {
    std::string text;
    if (!openSwkbd(text, "Addon URL (https://.../manifest.json or stremio://...)", "")) return;
    const std::string url = AddonManager::normalizeAddonUrl(text);
    if (url.empty()) return;
    m_addonTab = 0;
    installAddonAsync(url, "addon");
}

// Picks up addon links from custom_addons.txt on the SD card, one per line. Lines that were
// handled are commented out, so an addon uninstalled later does not come back.
int App::importAddonFile() {
    std::vector<std::string> lines;
    int added = 0, handled = 0;
    {
        std::ifstream in(ADDON_FILE);
        std::string line;
        while (std::getline(in, line)) {
            const size_t first = line.find_first_not_of(" \t\r\xEF\xBB\xBF");
            if (first != std::string::npos && line[first] != '#') {
                const std::string url = AddonManager::normalizeAddonUrl(line.substr(first));
                const auto addons = m_addonManager.getAddons();
                const bool known = std::any_of(addons.begin(), addons.end(), [&](const InstalledAddon& a) { return a.transportUrl == url; });
                if (!url.empty() && !known) {
                    InstalledAddon addon;
                    addon.transportUrl = url;
                    addon.enabled = true;
                    m_addonManager.addAddon(addon);
                    added++;
                }
                line = "# added " + line.substr(first);
                handled++;
            }
            lines.push_back(line);
        }
    }
    if (handled) {
        std::ofstream out(ADDON_FILE, std::ios::trunc);
        for (const auto& line : lines) out << line << '\n';
    }
    if (added) m_addonManager.saveConfig(CONFIG_FILE);
    return added;
}

void App::addAddonsFromFile() {
    const int added = importAddonFile();
    if (added == 0) {
        toast(std::string("No new links in ") + ADDON_FILE + " (one addon URL per line)", true);
        return;
    }
    m_addonTab = 0;
    toast("Added " + std::to_string(added) + (added == 1 ? " addon" : " addons"));
    refreshManifests(); // fills in names and catalogs, then reloads the board
}

void App::activateAddon(int index) {
    if (index < 0 || index >= (int)m_addonView.size()) return;
    const AddonEntry& entry = m_addonView[index];
    const std::string url = entry.addon.transportUrl, name = entry.addon.manifest.name;
    if (m_addonTab == 1) {
        if (entry.installed) toast(name + " is already installed");
        else installAddonAsync(url, name);
        return;
    }
    const bool enable = !entry.addon.enabled;
    toggleAddonAsync(url, name, enable);
    if (enable && AddonManager::getAddonCategoryBadge(entry.addon).find("Stream") != std::string::npos &&
        m_addonManager.getEnabledStreamAddonCount() >= 5 && !m_addonManager.getSuppressStreamAddonWarning()) {
        m_showStreamWarningPopup = true;
        m_streamWarningIndex = 0;
    }
}

void App::confirmUninstall(int index) {
    if (m_addonTab != 0 || index < 0 || index >= (int)m_addonView.size()) return;
    const InstalledAddon& addon = m_addonView[index].addon;
    if (addon.transportUrl.rfind("local:", 0) == 0) {
        toast("Local Media is built in: disable it instead", true);
        return;
    }
    m_confirmUninstallUrl = addon.transportUrl;
    m_confirmUninstallName = addon.manifest.name;
    m_confirmIndex = 0;
}

// ─── Addons screen ───────────────────────────

void App::rebuildAddonView() {
    const int revision = m_addonManager.revision();
    if (revision == m_addonViewRevision && m_addonTab == m_addonViewTab && m_addonCategory == m_addonViewCategory) return;

    // Follow the selected addon when the list is only re-sorted
    std::string selected;
    if (m_addonTab == m_addonViewTab && m_addonIndex < (int)m_addonView.size()) selected = m_addonView[m_addonIndex].addon.transportUrl;
    if (m_addonTab != m_addonViewTab || m_addonCategory != m_addonViewCategory) m_scroll.reset();
    m_addonViewRevision = revision;
    m_addonViewTab = m_addonTab;
    m_addonViewCategory = m_addonCategory;

    const auto installed = m_addonManager.getAddons();
    std::vector<AddonEntry> all;
    if (m_addonTab == 0) {
        for (const auto& a : installed) all.push_back({a, true});
    } else {
        for (const auto& c : COMMUNITY_ADDONS) {
            AddonEntry entry;
            entry.addon.transportUrl = c.url;
            entry.addon.manifest.name = c.name;
            entry.addon.manifest.description = c.description;
            for (const auto& name : c.provides) entry.addon.manifest.resources.push_back({name, {}, {}});
            for (const auto& a : installed) {
                if (a.transportUrl != c.url) continue;
                entry.installed = true;
                entry.addon = a;
            }
            entry.addon.manifest.name = c.name;
            if (entry.addon.manifest.logo.empty()) entry.addon.manifest.logo = AddonManager::getAddonFallbackLogo(c.url);
            all.push_back(std::move(entry));
        }
    }
    static const char* const CATEGORY[] = {"", "Catalog", "Stream", "Subtitles"};
    m_addonView.clear();
    m_addonIndex = 0;
    for (auto& entry : all) {
        if (AddonManager::getAddonCategoryBadge(entry.addon).find(CATEGORY[m_addonCategory]) == std::string::npos) continue;
        if (entry.addon.transportUrl == selected) m_addonIndex = (int)m_addonView.size();
        m_addonView.push_back(std::move(entry));
    }
}

void App::renderAddons() {
    rebuildAddonView();

    Filter tab, category, add, file;
    tab.options = {"Installed", "Community"};
    tab.selected = m_addonTab;
    tab.onSelect = [this](int i) { m_addonTab = i; };
    category.options = {"All kinds", "Catalogs", "Streams", "Subtitles"};
    category.selected = m_addonCategory;
    category.onSelect = [this](int i) { m_addonCategory = i; };
    add.label = "Add addon";
    add.icon = Icon::PLUS;
    add.action = [this]() { promptAddAddon(); };
    file.label = "Import from SD card";
    file.icon = Icon::ADDONS;
    file.action = [this]() { addAddonsFromFile(); };
    m_filters.push_back(std::move(tab));
    m_filters.push_back(std::move(category));
    m_filters.push_back(std::move(add));
    m_filters.push_back(std::move(file));

    if (m_addonView.empty()) {
        renderEmpty(Icon::ADDONS, "No addons of this kind", "Look in Community, or press Y to add one by URL.");
        return;
    }

    const int rowH = 104, x = CONTENT_X, w = CONTENT_R - CONTENT_X, viewH = CONTENT_B - CONTENT_Y;
    m_addonIndex = std::max(0, std::min(m_addonIndex, (int)m_addonView.size() - 1));
    m_scroll.reveal((float)m_addonIndex * rowH, (float)(m_addonIndex + 1) * rowH + 8, (float)viewH);
    m_scroll.tick((float)m_addonView.size() * rowH + 8, (float)viewH);
    setClip(x - 6, CONTENT_Y, w + 12, viewH);
    for (int i = (int)(m_scroll.pos / rowH); i < (int)m_addonView.size(); ++i) {
        const int y = CONTENT_Y + 6 + i * rowH - (int)m_scroll.pos;
        if (y > CONTENT_B) break;
        const AddonEntry& entry = m_addonView[i];
        const AddonManifest& manifest = entry.addon.manifest;
        const bool selected = m_zone == Zone::CONTENT && i == m_addonIndex;
        const bool dimmed = m_addonTab == 0 && !entry.addon.enabled;
        const int h = rowH - 10;
        fillRound(x, y, w, h, 14, selected ? SURFACE_HI : SURFACE);
        if (selected) strokeRound(x - 2, y - 2, w + 4, h + 4, 16, 2, TEXT_PRIMARY);
        hit(x, y, w, h,
            [this, i]() {
                m_zone = Zone::CONTENT;
                m_addonIndex = i;
                if (m_addonTab == 1) activateAddon(i);
            },
            [this, i]() { confirmUninstall(i); });

        const SDL_Color faded = {255, 255, 255, (Uint8)(dimmed ? 110 : 255)};
        SDL_Texture* logo = image(manifest.logo);
        int tw = 0, th = 0;
        if (logo) SDL_QueryTexture(logo, nullptr, nullptr, &tw, &th);
        if (logo && tw > 0 && th > 0) {
            const float scale = 64.0f / std::max(tw, th);
            fillRound(x + 50 - tw * scale / 2, y + h / 2 - th * scale / 2, tw * scale, th * scale, 8, faded, logo);
        } else {
            fillRound(x + 18, y + h / 2 - 32, 64, 64, 14, withAlpha(PURPLE, dimmed ? 50 : 110));
            drawIcon(Icon::ADDONS, x + 50, y + h / 2, 34, faded);
        }

        const int tx = x + 104, textW = w - 104 - 270;
        drawTextFit(manifest.name, tx, y + 9, textW - 70, dimmed ? TEXT_SECONDARY : TEXT_PRIMARY, m_fontBold);
        if (!manifest.version.empty()) {
            drawTextFit("v" + manifest.version, tx + std::min(textW - 70, textWidth(manifest.name, m_fontBold)) + 12, y + 13, 90, TEXT_FAINT, m_fontSmall);
        }
        std::string kind = AddonManager::getAddonCategoryBadge(entry.addon);
        kind = kind.substr(1, kind.size() - 2);
        if (!manifest.types.empty()) {
            kind += "  -  ";
            for (size_t t = 0; t < manifest.types.size() && t < 5; ++t) kind += (t ? ", " : "") + typeLabel(manifest.types[t]);
        }
        drawTextFit(kind, tx, y + 37, textW, {168, 148, 255, (Uint8)(dimmed ? 140 : 255)}, m_fontSmall);
        const bool custom = manifest.description.empty();
        drawTextFit(custom ? entry.addon.transportUrl : manifest.description, tx, y + 62, textW, TEXT_SECONDARY, m_fontSmall);

        const int cy = y + h / 2;
        if (m_addonTab == 1) {
            const char* label = entry.installed ? "Installed" : "Install";
            fillRound(x + w - 150, cy - 21, 130, 42, 21, entry.installed ? SURFACE_HI : GREEN);
            drawTextCentered(label, x + w - 85, cy - 12, TEXT_PRIMARY, m_fontNormal);
            continue;
        }
        const bool on = entry.addon.enabled;
        fillRound(x + w - 168, cy - 14, 54, 28, 14, on ? PURPLE : SURFACE_HI);
        fillRound(x + w - (on ? 139 : 165), cy - 11, 22, 22, 11, TEXT_PRIMARY);
        drawTextFit(on ? "Enabled" : "Disabled", x + w - 218, cy - 10, 80, TEXT_SECONDARY, m_fontSmall, true);
        hit(x + w - 260, y, 160, h, [this, i]() {
            m_zone = Zone::CONTENT;
            m_addonIndex = i;
            activateAddon(i);
        });
        if (entry.addon.transportUrl.rfind("local:", 0) != 0) {
            fillRound(x + w - 72, cy - 22, 44, 44, 22, SURFACE_HI);
            drawIcon(Icon::TRASH, x + w - 50, cy, 22, TEXT_SECONDARY);
            hit(x + w - 96, y, 96, h, [this, i]() {
                m_zone = Zone::CONTENT;
                m_addonIndex = i;
                confirmUninstall(i);
            });
        }
    }
    clearClip();
    drawScrollbar(m_scroll, x + w + 14, CONTENT_Y + 8, viewH - 16);
}

// ─── Settings ────────────────────────────────

std::vector<App::Setting> App::buildSettings() {
    std::vector<Setting> list;
    auto toggle = [&](const char* title, const char* description, bool on, std::function<void(bool)> set, bool sub = false) {
        list.push_back({title, description, "", on ? 1 : 0, sub, [this, on, set]() {
            set(!on);
            m_addonManager.saveConfig(CONFIG_FILE);
        }});
    };
    auto text = [&](const char* title, const char* description, const std::string& value, const char* prompt,
                    std::function<void(const std::string&)> set) {
        list.push_back({title, description, value, -1, false, [this, value, prompt, set]() {
            std::string typed;
            if (!openSwkbd(typed, prompt, value) || typed.empty()) return;
            set(typed);
            m_addonManager.saveConfig(CONFIG_FILE);
        }});
    };

    AddonManager& m = m_addonManager;
    toggle("Torrent streams", "Play torrents directly on the console.", m.getEnableTorrents(), [&m](bool on) { m.setEnableTorrents(on); });
    text("TorrServer URL", "Server used to stream torrents over the network.", m.getTorrServerHost(),
         "TorrServer URL (e.g. http://192.168.1.100:8090)", [&m](const std::string& v) { m.setTorrServerHost(v); });
    text("YouTube server", "Invidious server used by the YouTube section.", m.getYouTubeServer(),
         "Invidious server (e.g. 192.168.1.20:3000)", [this, &m](const std::string& v) {
             m.setYouTubeServer(youtube::normalizeServer(v));
             resetYouTube();
         });
    toggle("Hardware decoding", "Decode video on the GPU. Recommended.", m.getHwDecode(), [this, &m](bool on) {
        m.setHwDecode(on);
        m_player.setHwDec(on);
    });
    text("Subtitle language", "Language code used to pick subtitles, such as en, es or fr.", m.getSubtitleLang(),
         "Subtitle language code (e.g. en, es, fr)", [&m](const std::string& v) { m.setSubtitleLang(v); });
    toggle("Resource monitor", "Show memory, cache, CPU and network use at the bottom of the screen.", m.getShowResourceMonitor(),
           [&m](bool on) { m.setShowResourceMonitor(on); });
    if (m.getShowResourceMonitor()) {
        toggle("Memory", "", m.getShowRamUsage(), [&m](bool on) { m.setShowRamUsage(on); }, true);
        toggle("Cache", "", m.getShowCacheUsage(), [&m](bool on) { m.setShowCacheUsage(on); }, true);
        toggle("CPU", "", m.getShowCpuUsage(), [&m](bool on) { m.setShowCpuUsage(on); }, true);
        toggle("Network", "", m.getShowDataUsage(), [&m](bool on) { m.setShowDataUsage(on); }, true);
    }
    char used[32];
    snprintf(used, sizeof(used), "%.1f MB used", m_totalCacheBytes / 1048576.0);
    list.push_back({"Clear storage", "Delete cached images, logs, catalogs or your watch history.", used, -1, false, [this]() {
        updateCacheSizes();
        m_showClearCacheModal = true;
        m_clearCacheItemIndex = 0;
        m_clearHistory = false; // never preselect the user's library
    }});
    return list;
}

void App::runCacheCleanup() {
    m_showClearCacheModal = false;
    if (m_clearPosters) cleanCatalogImageCache();
    if (m_clearLogs) {
        if (FILE* f = fopen(LOG_FILE, "w")) {
            fputs("[App] Log truncated by user request.\n", f);
            fclose(f);
        }
    }
    if (m_clearHistory) {
        std::remove(LIB_FILE);
        std::remove((std::string(LIB_FILE) + ".bak").c_str()); // else the backup would bring it back
        m_library = Library();
        m_libraryDirty = true;
        m_homeDisplayDirty = true;
    }
    if (m_clearHomeCache) refreshHome();
    updateCacheSizes();
    toast("Storage cleared");
}

void App::renderSettings() {
    const auto settings = buildSettings();
    m_settingsIndex = std::max(0, std::min(m_settingsIndex, (int)settings.size() - 1));

    const int x = CONTENT_X, w = CONTENT_R - CONTENT_X, top = FILTER_Y + 6, viewH = CONTENT_B - top;
    auto height = [](const Setting& s) { return s.sub ? 54 : 84; };
    int total = 8, selectedTop = 0;
    for (int i = 0; i < (int)settings.size(); ++i) {
        if (i == m_settingsIndex) selectedTop = total;
        total += height(settings[i]);
    }
    m_scroll.reveal((float)selectedTop - 8, (float)selectedTop + height(settings[m_settingsIndex]) + 8, (float)viewH);
    m_scroll.tick((float)total + 8, (float)viewH);

    const std::string version = "Version " APP_VERSION;
    drawText(version, CONTENT_R - textWidth(version, m_fontSmall), 30, TEXT_SECONDARY, m_fontSmall);

    setClip(x - 6, top, w + 12, viewH);
    int y = top + 8 - (int)m_scroll.pos;
    for (int i = 0; i < (int)settings.size(); ++i) {
        const Setting& s = settings[i];
        const int indent = s.sub ? 40 : 0, h = height(s) - 8, rx = x + indent, rw = w - indent;
        const bool selected = m_zone == Zone::CONTENT && i == m_settingsIndex;
        fillRound(rx, y, rw, h, 14, selected ? SURFACE_HI : SURFACE);
        if (selected) strokeRound(rx - 2, y - 2, rw + 4, h + 4, 16, 2, TEXT_PRIMARY);
        drawText(s.title, rx + 24, y + (s.sub ? 11 : 13), TEXT_PRIMARY, m_fontNormal);
        if (!s.description.empty()) drawTextFit(s.description, rx + 24, y + 42, rw - 320, TEXT_SECONDARY, m_fontSmall);
        if (s.toggle >= 0) {
            fillRound(rx + rw - 78, y + h / 2 - 14, 54, 28, 14, s.toggle ? PURPLE : SURFACE_HI);
            fillRound(rx + rw - (s.toggle ? 49 : 75), y + h / 2 - 11, 22, 22, 11, TEXT_PRIMARY);
        } else {
            const int vw = std::min(260, textWidth(s.value, m_fontNormal));
            drawTextFit(s.value, rx + rw - 54 - vw, y + h / 2 - 12, 260, TEXT_SECONDARY, m_fontNormal);
            drawIcon(Icon::CHEVRON, rx + rw - 32, y + h / 2, 22, TEXT_SECONDARY, -90);
        }
        hit(rx, y, rw, h, [this, i, action = s.action]() {
            m_zone = Zone::CONTENT;
            m_settingsIndex = i;
            action();
        });
        y += height(s);
    }
    clearClip();
    drawScrollbar(m_scroll, x + w + 14, top + 8, viewH - 16);
}

} // namespace ss
