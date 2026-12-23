#pragma once
#ifdef __SWITCH__
#include <switch.h>
#endif
#include "types.h"
#include "core/addon_client.h"
#include "core/addon_manager.h"
#include "core/library.h"
#include "net/http_client.h"
#include "net/image_cache.h"
#include "player/player.h"
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_image.h>
#include <string>
#include <vector>
#include <mutex>
#include <set>
#include <thread>
#include <atomic>
#include <stdexcept>
#include <exception>
#include <condition_variable>
#include <chrono>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <unordered_map>

namespace ss {
struct CatalogRow;
namespace youtube { struct Playback; }

// Order must match ICONS in tools/make_icons.py
enum class Icon { HOME, DISCOVER, LIBRARY, ADDONS, SETTINGS, SEARCH, PLAY, CHEVRON, PLUS, CHECK, TRASH, STAR, CLOCK, FILM, TV, YOUTUBE };

class App {
public:
    App();
    ~App();
    bool init();
    void run();
    void shutdown();

private:
    void render();
    void renderPlayer();
    void detailWorkerLoop();

    // ─── Browsing UI (source/ui/) ─────
    void renderUi();
    void renderHome();
    void renderDiscover();
    void renderSearch();
    void renderYouTube();
    void renderDetail();
    void renderLibrary();
    void renderAddons();
    void renderSettings();
    void renderSideNav();
    void renderTopBar();
    void renderFilterBar();
    void renderHints();
    void renderOverlays();
    void handleUiInput(u64 kDown);
    void inputDetail(u64 kDown);
    void inputContent(u64 kDown);
    u64 navigationInput(u64 kDown, u64 kHeld);

    // Which part of the screen the D-pad is driving
    enum class Zone { NAV, FILTERS, CONTENT };
    Zone m_zone = Zone::CONTENT;
    int m_navIndex = 0;
    int m_filterIndex = 0;
    Screen m_detailReturn = Screen::HOME;
    void goTo(Screen screen);
    void leaveDetail();

    // One control of the filter bar: a dropdown when it has options, else a button
    struct Filter {
        std::string label;
        std::vector<std::string> options;
        int selected = 0;
        std::function<void(int)> onSelect;
        std::function<void()> action;
        Icon icon = Icon::CHEVRON;
    };
    std::vector<Filter> m_filters; // rebuilt every frame by the current screen
    void activateFilter(int index);
    void cycleFilter(int delta);
    int m_dropdown = -1;           // index of the open dropdown, -1 = none
    int m_dropdownIndex = 0;

    // Touch targets registered while drawing, so layout lives in one place
    struct Hit {
        SDL_Rect rect;
        std::function<void()> tap;
        std::function<void()> hold;
    };
    std::vector<Hit> m_hits;
    SDL_Rect m_clip = {0, 0, 1280, 720};
    void hit(int x, int y, int w, int h, std::function<void()> tap, std::function<void()> hold = nullptr);
    void activateHit(int x, int y, bool longPress);
    void setClip(int x, int y, int w, int h);
    void clearClip();

    // Eased scrolling that follows the selection, or the finger while dragging
    struct Scroller {
        float pos = 0, target = 0, velocity = 0, maxPos = 0;
        bool free = false; // moved by touch: don't snap back to the selection
        bool held = false; // finger moved it since the last tick
        void reveal(float top, float bottom, float view);
        void drag(float delta);
        void tick(float contentSize, float view);
        void reset() { *this = Scroller(); }
    };
    Scroller m_scroll;                 // vertical, current screen
    Scroller m_panelScroll;            // vertical, detail side panel
    Scroller m_dropScroll;             // vertical, open dropdown
    std::map<std::string, Scroller> m_rowScroll; // horizontal, home rows
    std::vector<SDL_Rect> m_rowRects;  // on-screen area of each visible home row
    std::vector<std::string> m_rowRectIds;
    int m_dragAxis = 0;                // 0 = undecided, 1 = horizontal, 2 = vertical
    void scrollBy(int dx, int dy);
    void selectionMoved();

    void drawPosterCard(const MetaItem& item, int x, int y, int w, bool selected);
    void renderGrid(const std::vector<MetaItem>& items, int& index, int x, int y, int w, int h, int cols, int posterW,
                    std::function<void(int)> onOpen, bool wide = false);
    bool moveGrid(u64 kDown, int& index, int count, int cols);
    void drawMetaLine(const MetaItem& item, int x, int y, int maxW);
    void drawScrollbar(const Scroller& scroller, int x, int y, int h);
    void renderEmpty(Icon icon, const std::string& title, const std::string& hint);
    void openItem(const MetaItem& item, const std::string& originUrl, const std::string& originName);
    void toggleLibrary(const MetaItem& item);
    const MetaItem* watchedSelection() const; // the selected title when it can be removed from the watched ones
    void clearWatched(const MetaItem& item);

    // Run a short background job; finished threads are reaped on the next call
    struct Task {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::list<Task> m_tasks;
    void runTask(std::function<void()> fn);

    // Transient message at the bottom of the screen
    std::mutex m_toastMutex;
    std::string m_toast;
    bool m_toastError = false;
    uint32_t m_toastTime = 0;
    void toast(const std::string& text, bool error = false);

    // Discover
    struct DiscoverCatalog {
        std::string addonName, transportUrl, type, id, name;
        std::vector<std::string> genres;
        bool genreRequired = false;
        bool pageable = false;
    };
    std::vector<DiscoverCatalog> m_discoverCatalogs;
    int m_discoverRevision = -1;
    std::string m_discoverType;
    std::string m_discoverKey;   // identifies the selected catalog
    std::string m_discoverGenre;
    std::vector<MetaItem> m_discoverItems;
    bool m_discoverEnd = false;
    bool m_discoverFailed = false;
    bool m_discoverLoading = false;
    struct DiscoverPage {
        int gen = 0;
        bool ok = false;
        std::vector<MetaItem> items;
    };
    std::mutex m_discoverMutex;  // guards m_discoverPages, filled by the loading thread
    std::vector<DiscoverPage> m_discoverPages;
    std::atomic<int> m_discoverGen{0};
    int m_discoverIndex = 0;
    static std::string discoverKey(const std::string& url, const std::string& type, const std::string& id);
    void syncDiscoverCatalogs();
    const DiscoverCatalog* currentDiscoverCatalog() const;
    void loadDiscover(bool nextPage);
    void openDiscover(const CatalogRow& row);
    void renderDiscoverPreview(const MetaItem& item);
    void refreshManifests();
    std::string catalogSignature() const;
    std::atomic<int> m_manifestRequests{0};
    std::atomic<bool> m_reloadHome{false}; // set by background jobs, handled on the main thread

    // Search
    void promptSearch();
    void loadSearchHistory();
    static void rememberQuery(const char* file, std::vector<std::string>& history, const std::string& query);
    static void loadQueries(const char* file, std::vector<std::string>& history);
    std::vector<std::string> m_searchHistory;
    int m_searchHistoryIndex = 0;
    std::atomic<int> m_searchGen{0};
    std::string m_searchType;
    std::vector<MetaItem> m_searchView; // filtered + sorted copy shown on screen
    bool m_searchDirty = true;          // guarded by m_searchMutex
    std::vector<std::string> m_searchTypes;
    void rebuildSearchView();

    // YouTube
    enum class YouTubeView { CHANNELS, FEED, POPULAR, SEARCH, CHANNEL }; // the first three match the "browse" filter
    struct YouTubeList {
        YouTubeView view = YouTubeView::POPULAR;
        std::string query;
        MetaItem channel; // CHANNEL view
        std::vector<MetaItem> items;
        std::string error, next;
        int index = 0, page = 0;
        bool started = false, end = false;
    };
    struct YouTubePage {
        int gen = 0;
        std::vector<MetaItem> items;
        std::string error, next;
    };
    void drawVideoCard(const MetaItem& item, int x, int y, int w, bool selected);
    void showYouTube(YouTubeView view);
    void loadYouTube(bool nextPage);
    void resetYouTube();
    void searchYouTube(const std::string& query);
    void promptYouTube();
    void promptYouTubeServer();
    void openYouTube(const std::string& videoId, const MetaItem* item);
    void openChannel(const MetaItem& item);
    bool leaveChannel(); // false when no channel page is open
    void youTubeMinus();
    bool followsChannel(const std::string& channelId) const;
    void toggleFollow(const MetaItem& item);
    void loadChannels();
    void saveChannels();
    void cancelYouTube();
    void updateYouTube();
    YouTubeList m_yt;
    std::vector<YouTubeList> m_ytBack;  // lists to return to from a channel page
    std::vector<MetaItem> m_ytChannels; // followed channels, A to Z
    std::vector<MetaItem> m_ytChannelInfo; // looked up in the background, guarded by m_ytMutex
    std::vector<std::string> m_ytHistory;
    int m_ytSort = 0, m_ytDate = 0, m_ytDuration = 0, m_ytKind = 0, m_ytChannelSort = 0;
    bool m_ytLoading = false;
    bool m_ytOpening = false, m_ytOpenOwnsMeta = false;
    MetaItem m_ytOpenItem;
    Screen m_ytReturn = Screen::YOUTUBE; // where the player goes back to after a YouTube video
    std::atomic<int> m_ytListGen{0}, m_ytOpenGen{0};
    std::mutex m_ytMutex; // guards the results below, filled by background jobs
    std::vector<YouTubePage> m_ytPages;
    std::unique_ptr<youtube::Playback> m_ytOpened;
    std::string m_ytOpenError;

    // Library
    int m_libraryScope = 0;
    std::string m_libraryType;
    int m_librarySort = 0;
    std::vector<MetaItem> m_libraryView;
    std::vector<std::string> m_libraryTypes;
    bool m_libraryDirty = true;
    void rebuildLibraryView();

    // Addons
    struct AddonEntry {
        InstalledAddon addon;
        bool installed = false;
    };
    std::vector<AddonEntry> m_addonView;
    int m_addonViewRevision = -1;
    int m_addonViewTab = -1;
    int m_addonCategory = 0;
    int m_addonViewCategory = -1;
    void activateAddon(int index);
    void confirmUninstall(int index);
    void rebuildAddonView();
    void promptAddAddon();
    void addAddonsFromFile();
    int importAddonFile();
    void installAddonAsync(const std::string& url, const std::string& name);
    void uninstallAddonAsync(const std::string& url, const std::string& name);
    void toggleAddonAsync(const std::string& url, const std::string& name, bool enable);
    void addonJob(const std::string& text, std::function<bool()> job);
    bool addonBusy();
    void setAddonAction(const std::string& text);
    int m_confirmIndex = 0;
    std::string m_confirmUninstallUrl;
    std::string m_confirmUninstallName;

    // Settings
    struct Setting {
        std::string title, description, value;
        int toggle = -1; // -1 = not a switch, else 0/1
        bool sub = false;
        std::function<void()> action;
    };
    std::vector<Setting> buildSettings();
    void runCacheCleanup();

    // Detail
    std::string m_detailAddonFilter;
    std::vector<int> visibleStreams() const;
    std::vector<int> seasonEpisodes() const;
    void moveStream(int delta);
    void cycleStreamAddon(int delta);
    void changeSeason(int delta);
    void openEpisode(int seasonIndex);
    void selectInitialEpisode();
    const Video* currentEpisode() const;
    void renderStreamPanel(int x, int y, int w, int h);
    void renderEpisodePanel(int x, int y, int w, int h);
    void playSelectedStream();
    void toggleAllSources();
    void streamLines(const Stream& s, std::string& line1, std::string& line2);

    // ─── Drawing helpers (source/ui/draw.cpp) ────
    struct TextEntry {
        SDL_Texture* texture = nullptr;
        int w = 0, h = 0;
        uint32_t lastFrame = 0;
    };
    std::unordered_map<std::string, TextEntry> m_textCache;
    uint32_t m_frame = 0;
    const TextEntry* textTexture(const std::string& text, TTF_Font* font, int maxW, bool wrap, int maxLines);
    void trimTextCache();
    void clearTextCache();
    void drawTextFit(const std::string& text, int x, int y, int maxW, SDL_Color color, TTF_Font* font, bool centered = false);
    int textWidth(const std::string& text, TTF_Font* font);
    void drawIcon(Icon icon, int cx, int cy, int size, SDL_Color color, double angle = 0);
    void fillRound(float x, float y, float w, float h, float r, SDL_Color color, SDL_Texture* tex = nullptr,
                   const SDL_FRect* uv = nullptr);
    void strokeRound(float x, float y, float w, float h, float r, float thickness, SDL_Color color);
    void drawGradient(int x, int y, int w, int h, SDL_Color tl, SDL_Color tr, SDL_Color br, SDL_Color bl);
    static std::string imageKey(const std::string& url, int maxW);
    SDL_Texture* image(const std::string& url, int maxW = 0);

    void drawText(const std::string& text, int x, int y,
                  SDL_Color color = {255,255,255,255}, TTF_Font* font = nullptr);
    void drawTextCentered(const std::string& text, int cx, int y,
                          SDL_Color color = {255,255,255,255}, TTF_Font* font = nullptr);
    int drawTextWrapped(const std::string& text, int x, int y, int wrapWidth,
                        SDL_Color color = {255,255,255,255}, TTF_Font* font = nullptr, int maxHeight = 0);
    void drawRect(int x, int y, int w, int h, SDL_Color color);
    void drawFilledRect(int x, int y, int w, int h, SDL_Color color);
    void drawRoundRect(int x, int y, int w, int h, int r, SDL_Color color);
    void drawFilledRoundRect(int x, int y, int w, int h, int r, SDL_Color color);
    void drawSpinner(int cx, int cy, int radius);
    void handleInput();
    // Returns false when the user cancels
    bool openSwkbd(std::string& output, const std::string& header = "", const std::string& initialText = "");

    void loadHomeCatalogs(bool force = false);
    void cleanCatalogImageCache();
    void refreshHome();
    const std::vector<CatalogRow>& getHomeDisplayCatalogs();
    static std::string rowKey(const CatalogRow& row);
    void saveCurrentPlaybackProgress();
    void performSearch(const std::string& query);
    void loadDetail(const std::string& type, const std::string& id);
    void playStream(const Stream& stream);
    void leavePlayer();
    void startTorrentPolling();

    SDL_Window* m_window = nullptr;
    SDL_Renderer* m_renderer = nullptr;
    SDL_GameController* m_gameController = nullptr;
    TTF_Font* m_fontNormal = nullptr;
    TTF_Font* m_fontSmall = nullptr;
    TTF_Font* m_fontLarge = nullptr;
    TTF_Font* m_fontBold = nullptr;
    TTF_Font* m_fontTitle = nullptr;
    SDL_Texture* m_iconTexture = nullptr;
    SDL_Texture* m_pillTexture = nullptr;

    HttpClient m_http;
    HttpClient m_homeHttp;
    HttpClient m_imageHttp;
    AddonClient m_addonClient;
    AddonClient m_homeClient;
    AddonManager m_addonManager;
    Library m_library;
    ImageCache* m_imageCache = nullptr;
    Player m_player;

    void handleInputForPad(u64 kDown, u64 kHeld = 0, u64 kUp = 0);
    void handleTouch(int x, int y);
    void handleDrag(int dx, int dy);
    void handleLongPress(int x, int y);
    void triggerSkipIndicator(double deltaSec);

    Screen m_screen = Screen::HOME;
    bool m_running = true;

    std::vector<CatalogRow> m_homeCatalogs;
    std::vector<CatalogRow> m_cachedDisplayCatalogs;
    std::atomic<bool> m_homeDisplayDirty{true};
    uint32_t m_lastLocalScanTime = 0;
    std::vector<MetaItem> m_cachedLocalVideos;
    int m_homeRowIndex = 0;
    int m_homeColIndex = 0;
    std::string m_homeType; // "" = all, else a type group from typeGroup()
    std::vector<std::string> m_homeTypes;

    std::string m_searchQuery;
    int m_searchSort = 0; // 0 = relevance, 1 = newest, 2 = rating, 3 = A-Z
    std::vector<MetaItem> m_searchResults;
    int m_searchIndex = 0;

    MetaItem m_detailMeta;
    std::vector<Stream> m_detailStreams;
    int m_detailStreamIndex = 0;
    
    enum class DetailFocus { EPISODES, STREAMS };
    DetailFocus m_detailFocus = DetailFocus::STREAMS;

    bool m_detailEpisodeSelected = false;
    int m_detailEpisodeIndex = 0;
    std::vector<Video> m_detailEpisodes;       // ALL episodes (all seasons)
    std::vector<int>   m_detailSeasons;        // sorted unique season numbers
    int m_detailSeasonFilter = 0;              // index into m_detailSeasons (0 = first season)
    void loadEpisodeStreams(const std::string& epId);
    void loadAdditionalStreams();
    void filterStreamsToOriginAddon();
    std::vector<MetaItem> scanLocalVideos();

    std::string m_detailOriginAddonUrl;
    std::string m_detailOriginAddonName;
    bool m_detailFromStreamAndCatalogAddon = false;
    bool m_detailShowAllAddons = false;


    int m_libraryIndex = 0;
    int m_addonTab = 0; // 0 = Installed, 1 = Discover
    int m_addonIndex = 0;
    std::string m_addonActionText;
    int m_settingsIndex = 0;
    std::atomic<bool> m_loading{false};
    std::atomic<bool> m_loadingStreams{false};
    std::mutex m_streamsMutex;
    std::atomic<bool> m_loadingHome{false};
    std::mutex m_homeMutex;

    // Clear Cache modal dialog state
    bool m_showClearCacheModal = false;
    int m_clearCacheItemIndex = 0;
    bool m_clearPosters = true;
    bool m_clearLogs = true;
    bool m_clearHomeCache = true;
    bool m_clearHistory = true;

    // Cache size tracking
    uint32_t m_lastCacheCalcTime = 0;
    uint64_t m_cachedImgBytes = 0;
    uint64_t m_cachedLogBytes = 0;
    uint64_t m_cachedHomeBytes = 0;
    uint64_t m_cachedHistoryBytes = 0;
    uint64_t m_totalCacheBytes = 0;
    void updateCacheSizes();
    void renderResourceHUD();

    // Torrent streaming state
    std::string m_lastPlayingMagnet;
    std::string m_torrentStatString;
    int m_torrentPeers = 0;
    double m_torrentSpeed = 0.0;
    int m_torrentPreloadPercent = -1;
    bool m_torrentBuffering = false;
    bool m_torrentPollingActive = false;
    bool m_pendingTorrentPlay = false;
    std::string m_pendingTorrentHeaders;
    bool m_torrentFailed = false;
    std::string m_torrentErrorMsg;
    std::mutex m_torrentMutex;
    std::thread m_torrentPollingThread;
    std::thread m_homeLoadingThread;
    std::atomic<bool> m_loadingSearch{false};
    std::mutex m_searchMutex;
    std::atomic<bool> m_loadingDetail{false};
    std::atomic<int> m_detailGeneration{0};
    
    // Persistent worker thread to prevent thread exhaustion
    std::thread m_detailWorkerThread;
    std::mutex m_workerMutex;
    std::condition_variable m_workerCv;
    bool m_workerRunning = false;
    int m_workerTask = 0; // 0=none, 1=meta+streams, 2=episode_streams, 3=additional_streams
    std::string m_workerType;
    std::string m_workerId;
    std::string m_workerMetaName;
    std::string m_workerExclude;
    int m_workerSeason = 1;
    int m_workerEpisode = 1;
    int m_workerGen = 0;
    std::thread m_installThread;
    uint32_t m_osdShowTime = 0;

    bool m_mouseDown = false;
    int m_startMouseX = 0;
    int m_startMouseY = 0;
    int m_lastMouseX = 0;
    int m_lastMouseY = 0;
    uint32_t m_mouseStartTime = 0;
    bool m_mouseDragging = false;
    bool m_mouseLongPressed = false;
    int m_dragAccumX = 0;
    int m_dragAccumY = 0;

    // Double tap state
    uint32_t m_lastTapTime = 0;
    int m_lastTapX = 0;
    int m_lastTapY = 0;

    // Touch & Gesture tracking
    int m_touchStartX = 0;
    int m_touchStartY = 0;
    int m_playerTouchGesture = 0; // 0 = none, 1 = brightness, 2 = volume, 3 = scrub

    // Scrubbing state
    bool m_isScrubbing = false;
    double m_scrubStartPos = 0.0;
    double m_scrubCurrentPos = 0.0;

    // Skip indicator HUD state
    double m_skipDelta = 0.0;
    uint32_t m_skipShowTime = 0;

    // Brightness & Volume HUD state
    float m_brightness = 1.0f;
    uint32_t m_brightnessShowTime = 0;
    uint32_t m_volumeShowTime = 0;

    // Resume playback state
    bool m_needsResume = false;
    double m_resumeProgress = 0.0;

    // 2X Speed & Joycon long-press handling
    bool m_is2xSpeed = false;
    uint32_t m_rButtonDownTime = 0;
    bool m_rButtonLongPressed = false;

    // Subtitle & Audio track overlay lists state
    bool m_showSubList = false;
    bool m_showAudioList = false;
    int m_subListIndex = 0;
    int m_audioListIndex = 0;

    // Addon Subtitle search & selection state
    bool m_subAddonMode = false;
    std::atomic<bool> m_subAddonLoading{false};
    std::vector<Subtitle> m_addonSubtitles;
    int m_subAddonIndex = 0;
    std::mutex m_subMutex;
    std::thread m_subSearchThread;
    std::atomic<int> m_subSearchGen{0};
    std::string m_currentPlayingId;
    std::string m_currentPlayingType;
    std::string m_currentPlayingEpisodeId;
    bool m_wasPlayingBeforeSubSearch = true;
    void fetchAddonSubtitles();
    void applyAddonSubtitle(const Subtitle& sub);
    void cancelAddonSubtitle();

    // Quality (stream) switcher overlay state
    bool m_showQualityList = false;
    int m_qualityListIndex = 0;

    // Stream Addon Performance Warning Modal Popup state
    bool m_showStreamWarningPopup = false;
    int m_streamWarningIndex = 0; // 0 = Cancel, 1 = Don't Show Again

#ifdef __SWITCH__
    static constexpr const char* DATA_DIR    = "sdmc:/switch/switchstream/";
    static constexpr const char* CONFIG_FILE = "sdmc:/switch/switchstream/addons.json";
    static constexpr const char* LIB_FILE    = "sdmc:/switch/switchstream/library.json";
    static constexpr const char* CACHE_DIR   = "sdmc:/switch/switchstream/imgcache";
    static constexpr const char* HOME_CACHE  = "sdmc:/switch/switchstream/home_cache.json";
    static constexpr const char* LOG_FILE    = "sdmc:/switch/switchstream/log.txt";
    static constexpr const char* SEARCH_FILE = "sdmc:/switch/switchstream/search_history.txt";
    static constexpr const char* YOUTUBE_FILE = "sdmc:/switch/switchstream/youtube_history.txt";
    static constexpr const char* CHANNEL_FILE = "sdmc:/switch/switchstream/youtube_channels.txt";
    static constexpr const char* ADDON_FILE  = "sdmc:/switch/switchstream/custom_addons.txt";
#else
    static constexpr const char* DATA_DIR    = "./switchstream_data/";
    static constexpr const char* CONFIG_FILE = "./switchstream_data/addons.json";
    static constexpr const char* LIB_FILE    = "./switchstream_data/library.json";
    static constexpr const char* CACHE_DIR   = "./switchstream_data/imgcache";
    static constexpr const char* HOME_CACHE  = "./switchstream_data/home_cache.json";
    static constexpr const char* LOG_FILE    = "./switchstream_data/log.txt";
    static constexpr const char* SEARCH_FILE = "./switchstream_data/search_history.txt";
    static constexpr const char* YOUTUBE_FILE = "./switchstream_data/youtube_history.txt";
    static constexpr const char* CHANNEL_FILE = "./switchstream_data/youtube_channels.txt";
    static constexpr const char* ADDON_FILE  = "./switchstream_data/custom_addons.txt";
#endif

    struct DownloadJob {
        std::string url;
        int maxW = 0; // 0 = poster size
    };

    struct DownloadedImage {
        std::string url;
        int maxW = 0;
        std::string data;
    };
    std::vector<DownloadedImage> m_downloadedQueue;
    std::mutex m_downloadedMutex;
    std::set<std::string> m_loadingPosters;
    std::set<std::string> m_failedPosters;

    static constexpr int NUM_DOWNLOAD_WORKERS = 6;
    std::mutex m_downloadQueueMutex;
    std::vector<DownloadJob> m_downloadQueue;
    std::vector<std::thread> m_downloadWorkers;
    bool m_downloadWorkerRunning = false;
    std::condition_variable m_downloadQueueCV;
    void downloadWorkerLoop();

    std::string getDiskCachePath(const std::string& key);
    bool readDiskCache(const std::string& path, std::string& outData);
    void writeDiskCache(const std::string& path, const std::string& data);
    void prequeuePosters(const std::vector<CatalogRow>& rows, int maxRows = 3);
    bool saveHomeCache(const std::string& path, const std::vector<CatalogRow>& catalogs);
    bool loadHomeCache(const std::string& path, std::vector<CatalogRow>& outCatalogs);

    // Shutdown coordination — allows sleeping threads to wake immediately
    std::atomic<bool> m_shuttingDown{false};
    std::mutex m_shutdownMtx;
    std::condition_variable m_shutdownCv;
};
} // namespace ss
