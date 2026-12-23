#pragma once

// ─────────────────────────────────────────────
// Addon Manager — Manages installed addons
// Aggregates results across all addons
// ─────────────────────────────────────────────

#include "types.h"
#include <vector>
#include <string>
#include <mutex>
#include <functional>
#include <atomic>
#include <set>

namespace ss {

class AddonClient;

// A single catalog row for the home screen
struct CatalogRow {
    std::string addonName;
    std::string catalogName;
    std::string type;
    std::string catalogId;
    std::string transportUrl;
    std::vector<MetaItem> items;
    int sortOrder = 0;
    bool watching = false; // the Continue Watching row
};

class AddonManager {
public:
    // Home feed requests go through their own client so reloading the home
    // screen can cancel them without aborting a search or stream lookup.
    AddonManager(AddonClient& client, AddonClient& homeClient);

    // Load installed addons from SD card config
    bool loadConfig(const std::string& configPath);

    // Save installed addons to SD card
    bool saveConfig(const std::string& configPath) const;

    // Turn user input (stremio:// link, /configure page, bare host...) into a manifest URL
    static std::string normalizeAddonUrl(const std::string& input);

    // Install addon by transport URL. Fails with a user-facing message in `err`
    // when the manifest can't be fetched or the addon is already installed.
    bool installAddon(const std::string& transportUrl, std::string* err = nullptr, std::string* nameOut = nullptr);

    // Re-download the manifest of enabled addons (once per run). True if any was updated.
    bool refreshManifests(std::function<bool()> shouldCancel = nullptr);

    // Changes whenever the addon list or a manifest changes
    int revision() const { return m_revision.load(); }

    // Fetch one page of a catalog, optionally filtered by genre
    bool fetchCatalogPage(const std::string& transportUrl, const std::string& type,
                          const std::string& catalogId, const std::string& genre,
                          int skip, CatalogResponse& out);

    // Directly register an addon without blocking on network manifest fetch
    void addAddon(const InstalledAddon& addon);

    // Remove addon by ID
    void removeAddon(const std::string& addonId);

    // Toggle addon enabled/disabled status
    void toggleAddon(const std::string& addonId);

    // Directly set enabled state for an addon by ID or transport URL
    void setAddonEnabled(const std::string& addonIdOrUrl, bool enabled);

    bool getV2DefaultsApplied() const { return m_v2DefaultsApplied; }
    void setV2DefaultsApplied(bool applied) { m_v2DefaultsApplied = applied; }

    // Get all installed addons
    std::vector<InstalledAddon> getAddons() const;

    // ─── Aggregated queries ──────────────────

    // Get home screen catalog rows (one per catalog across all addons)
    // Only fetches first page (lightweight)
    std::vector<CatalogRow> getHomeCatalogs(const std::string& type = "");

    // Progressive streaming of catalog rows as soon as each individual row finishes
    void getHomeCatalogsProgressive(
        const std::string& type,
        std::function<void(CatalogRow&& row)> onRowLoaded,
        std::function<bool()> shouldCancel = nullptr);

    // Search every enabled addon in parallel. onResults is called from worker threads,
    // once per matching catalog as soon as it answers; returns when all are done.
    void search(const std::string& query, std::function<void(std::vector<MetaItem>&&)> onResults);

    // Get meta from best available addon
    bool getMeta(const std::string& type, const std::string& id, MetaResponse& out);

    // Get streams across addons (with optional single-addon filter or exclusion)
    std::vector<Stream> getAllStreams(const std::string& type,
                                     const std::string& videoId,
                                     const std::string& onlyAddonUrl = "",
                                     const std::string& excludeAddonUrl = "");

    // TMDB and Addon capability helpers
    static bool isTmdbAddon(const std::string& name, const std::string& id, const std::string& url);
    bool hasTmdbAddon() const;
    bool isStreamProvider(const std::string& transportUrl) const;
    bool isStreamAndCatalogAddon(const std::string& transportUrl) const;
    std::string getAddonNameByUrl(const std::string& transportUrl) const;

    // Get subtitles from all addons
    std::vector<Subtitle> getAllSubtitles(const std::string& type, const std::string& id);

    std::string getTorrServerHost() const { return m_torrserverHost; }
    void setTorrServerHost(const std::string& host) {
        m_torrserverHost = host;
        while (!m_torrserverHost.empty() && m_torrserverHost.back() == '/') {
            m_torrserverHost.pop_back();
        }
    }

    bool getHwDecode() const { return m_hwDecode; }
    void setHwDecode(bool enable) { m_hwDecode = enable; }

    std::string getSubtitleLang() const { return m_subtitleLang; }
    void setSubtitleLang(const std::string& lang) { m_subtitleLang = lang; }

    bool getEnableTorrents() const { return m_enableTorrents; }
    void setEnableTorrents(bool enable) { m_enableTorrents = enable; }

    bool getSuppressStreamAddonWarning() const { return m_suppressStreamAddonWarning; }
    void setSuppressStreamAddonWarning(bool suppress) { m_suppressStreamAddonWarning = suppress; }

    // Resource / Memory Monitor settings
    // Invidious server used by the YouTube section, "" = not set
    std::string getYouTubeServer() const { return m_youtubeServer; }
    void setYouTubeServer(const std::string& url) { m_youtubeServer = url; }

    bool getShowResourceMonitor() const { return m_showResourceMonitor; }
    void setShowResourceMonitor(bool show) { m_showResourceMonitor = show; }

    bool getShowRamUsage() const { return m_showRamUsage; }
    void setShowRamUsage(bool show) { m_showRamUsage = show; }

    bool getShowCacheUsage() const { return m_showCacheUsage; }
    void setShowCacheUsage(bool show) { m_showCacheUsage = show; }

    bool getShowCpuUsage() const { return m_showCpuUsage; }
    void setShowCpuUsage(bool show) { m_showCpuUsage = show; }

    bool getShowDataUsage() const { return m_showDataUsage; }
    void setShowDataUsage(bool show) { m_showDataUsage = show; }

    // Count enabled stream-providing addons (excluding catalog-only or subtitle-only addons)
    int getEnabledStreamAddonCount() const;

    // Fallback resolvers to ensure no addon ever has empty display fields
    static std::string getAddonFallbackName(const std::string& url);
    static std::string getAddonFallbackDesc(const std::string& url);
    static std::string getAddonFallbackId(const std::string& url);
    static std::string getAddonFallbackLogo(const std::string& url);
    static std::string getAddonCategoryBadge(const InstalledAddon& addon);
    static std::vector<CatalogDef> getAddonFallbackCatalogs(const std::string& url);
    static bool itemMatchesQuery(const std::string& title, const std::string& query);

private:
    // Sort installed addons so enabled/active ones are at the top and disabled ones below
    void sortAddons();

    // Ensure manifest is fetched on the fly if it failed at startup
    void ensureManifest(InstalledAddon& addon);

    // Check if addon handles this resource for this type/id
    bool addonHandles(const InstalledAddon& addon,
                      const std::string& resource,
                      const std::string& type,
                      const std::string& id = "") const;

    AddonClient& m_client;
    AddonClient& m_homeClient;
    std::atomic<int> m_revision{0};
    std::set<std::string> m_freshManifests; // guarded by m_addonsMutex
    std::vector<InstalledAddon> m_addons;
    mutable std::mutex m_addonsMutex;
    std::string m_youtubeServer;
    std::string m_torrserverHost = "http://127.0.0.1:8090";
    bool m_hwDecode = true;
    std::string m_subtitleLang = "en";
    bool m_enableTorrents = true; // Default: true (out-of-the-box streaming support)
    bool m_suppressStreamAddonWarning = false;
    bool m_showResourceMonitor = false;
    bool m_showRamUsage = true;
    bool m_showCacheUsage = true;
    bool m_showCpuUsage = true;
    bool m_showDataUsage = true;
    bool m_v2DefaultsApplied = false;
};

} // namespace ss
