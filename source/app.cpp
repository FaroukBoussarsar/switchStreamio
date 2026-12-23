// SwitchStream — App implementation (Init, Input, Render loop)
#include "app.h"
#include "net/youtube.h"
#include <cstdio>
#include <cmath>
#include <algorithm>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <thread>
#include <future>
#include <sstream>
#include <fstream>
#include <regex>
#include <unordered_set>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#ifdef __SWITCH__
#include <switch.h>
#include <malloc.h>
#else
#include <sys/resource.h>
#endif
#include "torrent/torrent.h"
#include "torrent/torrent_stream.h"
#include "pill_asset.h"
#include "ui/theme.h"
#include "ui/icons_asset.h"

namespace ss {

static bool isFourKOrHigher(const Stream& s) {
    std::string hay = s.name + " " + s.title;
    for (char& c : hay) c = (char)tolower((unsigned char)c);

    if (hay.find("2160") != std::string::npos ||
        hay.find("uhd") != std::string::npos ||
        hay.find("4320") != std::string::npos ||
        hay.find("8k") != std::string::npos) {
        return true;
    }

    size_t pos = 0;
    while ((pos = hay.find("4k", pos)) != std::string::npos) {
        bool leftOk = (pos == 0 || !isalnum((unsigned char)hay[pos - 1]));
        bool rightOk = (pos + 2 >= hay.size() || !isalnum((unsigned char)hay[pos + 2]));
        if (leftOk && rightOk) return true;
        pos += 2;
    }

    return false;
}

App::App()
    : m_addonClient(m_http)
    , m_homeClient(m_homeHttp)
    , m_addonManager(m_addonClient, m_homeClient)
{}

App::~App() {
    shutdown();
}

bool App::init() {
    // SDL init
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) < 0) return false;
    if (TTF_Init() < 0) return false;
    int imgFlags = IMG_INIT_PNG | IMG_INIT_JPG | IMG_INIT_WEBP;
    if ((IMG_Init(imgFlags) & (IMG_INIT_PNG | IMG_INIT_JPG)) == 0) return false;

#ifdef __SWITCH__
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/switchstream", 0777);
    mkdir("sdmc:/switch/switchstream/imgcache", 0777);
    if (R_SUCCEEDED(lblInitialize())) {
        float currentBrt = 1.0f;
        if (R_SUCCEEDED(lblGetCurrentBrightnessSetting(&currentBrt))) {
            m_brightness = std::clamp(currentBrt, 0.05f, 1.0f);
        }
    }
#else
    system("mkdir -p ./switchstream_data/imgcache");
#endif

    m_downloadWorkerRunning = true;
    m_downloadWorkers.clear();
    for (int i = 0; i < NUM_DOWNLOAD_WORKERS; ++i) {
        m_downloadWorkers.emplace_back(&App::downloadWorkerLoop, this);
    }
    
    m_workerRunning = true;
    m_detailWorkerThread = std::thread(&App::detailWorkerLoop, this);

    // Use windowed mode on Linux for easier debugging, fullscreen on Switch
#ifdef __SWITCH__
    m_window = SDL_CreateWindow("SwitchStream",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        SCREEN_W, SCREEN_H, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_OPENGL);
#else
    m_window = SDL_CreateWindow("SwitchStream (Simulator)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        SCREEN_W, SCREEN_H, SDL_WINDOW_SHOWN | SDL_WINDOW_OPENGL);
#endif
    if (!m_window) return false;

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    m_renderer = SDL_CreateRenderer(m_window, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!m_renderer) return false;

    // Hide the default SDL mouse cursor so touch doesn't feel like a mouse pointer
    SDL_ShowCursor(SDL_DISABLE);

#ifdef __SWITCH__
    // Load system font (Switch has a shared font we can use)
    PlFontData fontData;
    plGetSharedFontByType(&fontData, PlSharedFontType_Standard);
    SDL_RWops* fontRW = SDL_RWFromMem(fontData.address, fontData.size);
    m_fontNormal = TTF_OpenFontRW(fontRW, 0, 20);
    fontRW = SDL_RWFromMem(fontData.address, fontData.size);
    m_fontSmall  = TTF_OpenFontRW(fontRW, 0, 16);
    fontRW = SDL_RWFromMem(fontData.address, fontData.size);
    m_fontLarge  = TTF_OpenFontRW(fontRW, 0, 28);
    fontRW = SDL_RWFromMem(fontData.address, fontData.size);
    m_fontBold   = TTF_OpenFontRW(fontRW, 0, 20);
    fontRW = SDL_RWFromMem(fontData.address, fontData.size);
    m_fontTitle  = TTF_OpenFontRW(fontRW, 0, 40);
#else
    // On Linux, try common system fonts
    const char* fontPaths[] = {
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/libreoffice/opens___.ttf"
    };
    const char* selectedPath = nullptr;
    for (const char* path : fontPaths) {
        FILE* f = fopen(path, "r");
        if (f) {
            fclose(f);
            selectedPath = path;
            break;
        }
    }
    if (selectedPath) {
        m_fontNormal = TTF_OpenFont(selectedPath, 20);
        m_fontSmall  = TTF_OpenFont(selectedPath, 16);
        m_fontLarge  = TTF_OpenFont(selectedPath, 28);
        m_fontBold   = TTF_OpenFont(selectedPath, 20);
        m_fontTitle  = TTF_OpenFont(selectedPath, 40);
    }
#endif

    if (!m_fontNormal || !m_fontSmall || !m_fontLarge || !m_fontBold || !m_fontTitle) return false;
    TTF_SetFontStyle(m_fontBold, TTF_STYLE_BOLD);
    TTF_SetFontStyle(m_fontTitle, TTF_STYLE_BOLD);

    if (SDL_RWops* rw = SDL_RWFromConstMem(kIconsPngData, (int)kIconsPngSize)) {
        m_iconTexture = IMG_LoadTexture_RW(m_renderer, rw, 1);
    }

    // Image cache — 128MB max (lightweight, fits 250+ posters smoothly)
    m_imageCache = new ImageCache(m_renderer, 128);

    // Load custom loading pill asset (RomFS with embedded memory fallback)
    m_pillTexture = IMG_LoadTexture(m_renderer, "romfs:/assets/pill.png");
    if (!m_pillTexture) {
        m_pillTexture = IMG_LoadTexture(m_renderer, "romfs/assets/pill.png");
    }
    if (!m_pillTexture) {
        m_pillTexture = IMG_LoadTexture(m_renderer, "./romfs/assets/pill.png");
    }
    if (!m_pillTexture) {
        SDL_RWops* rw = SDL_RWFromConstMem(kPillPngData, (int)kPillPngSize);
        if (rw) {
            m_pillTexture = IMG_LoadTexture_RW(m_renderer, rw, 1);
        }
    }
    if (m_pillTexture) {
        SDL_SetTextureBlendMode(m_pillTexture, SDL_BLENDMODE_BLEND);
    }

    // Load saved data
    m_addonManager.loadConfig(CONFIG_FILE);
    m_library.load(LIB_FILE);

    {
        const std::string newYastreamUrl = "https://yastream-dev.tamthai.de/eyJjYXRhbG9ncyI6WyJraXNza2guc2VyaWVzLktvcmVhbiIsImtpc3NraC5tb3ZpZS5DaGluZXNlIiwia2lzc2toLm1vdmllLktvcmVhbiIsImtpc3NraC5zZXJpZXMuQ2hpbmVzZSIsImtpc3NraC5tb3ZpZS5VUyIsImtpc3NraC5zZXJpZXMuVVMiLCJraXNza2gubW92aWUuVGhhaSIsImtpc3NraC5zZXJpZXMuVGhhaSIsImtpc3NraC5tb3ZpZS5QaGlsaXBwaW5lIiwia2lzc2toLnNlcmllcy5QaGlsaXBwaW5lIiwia2lzc2toLnNlcmllcy5KYXBhbmVzZSIsImtpc3NraC5tb3ZpZS5Ib25na29uZyIsImtpc3NraC5zZXJpZXMuSG9uZ2tvbmciLCJraXNza2gubW92aWUuSmFwYW5lc2UiLCJraXNza2gubW92aWUuVGFpd2FuZXNlIiwia2lzc2toLnNlcmllcy5UYWl3YW5lc2UiLCJvbmV0b3VjaHR2LnNlcmllcy5Lb3JlYW4iLCJvbmV0b3VjaHR2LnNlcmllcy5Qb3B1bGFyIiwib25ldG91Y2h0di5zZXJpZXMuQ2hpbmVzZSIsIm9uZXRvdWNodHYuc2VyaWVzLlRoYWkiLCJraXNza2guc2VyaWVzLlNlYXJjaCIsImtpc3NraC5tb3ZpZS5TZWFyY2giLCJvbmV0b3VjaHR2LnNlcmllcy5TZWFyY2giLCJpZHJhbWEuc2VyaWVzLmlEcmFtYSIsImlkcmFtYS5zZXJpZXMuU2VhcmNoIl0sImNhdGFsb2ciOlsia2lzc2toIiwib25ldG91Y2h0diJdLCJzdHJlYW0iOlsia2lzc2toIiwib25ldG91Y2h0diIsIm1rdmRyYW1hIiwiaWRyYW1hIiwia2twaGltIiwib3BoaW0iXSwibnNmdyI6dHJ1ZSwiaW5mbyI6dHJ1ZSwicG9zdGVyIjoicnBkYiIsIm1mcFVybCI6IiIsInRiS2V5IjoiIiwibWZwUGFzcyI6IiJ9/manifest.json";
        const std::string realTmdbUrl = "https://94c8cb9f702d-tmdb-addon.baby-beamup.club/manifest.json";
        const std::string workingTmdbUrl = "https://61ab9c85a149-tmdb-collections.baby-beamup.club/%7B%7D/manifest.json";
        const std::string workingYukiUrl = "https://stremio.yukistreams.xyz/p.HXHmDIcjXC6fRbCr/manifest.json";

        const std::vector<std::string> defaultAddons = {
            "https://v3-cinemeta.strem.io/manifest.json",
            realTmdbUrl,
            workingTmdbUrl,
            "https://torrentsdb.com/manifest.json",
            "https://torrentio.strem.fun/manifest.json",
            "https://ce8c71dcef3b-filtorrent.baby-beamup.club/manifest.json",
            "https://dramayo.stream/manifest.json",
            "https://87d6a6ef6b58-webstreamrmbg.baby-beamup.club/manifest.json",
            "https://7a82163c306e-stremio-netflix-catalog-addon.baby-beamup.club/manifest.json",
            newYastreamUrl,
            workingYukiUrl,
            "https://83e20802dcf1-kdramacrush.baby-beamup.club/manifest.json",
            "https://indiastreams.rdata.in/manifest.json",
            "https://opensubtitles-v3.strem.io/manifest.json"
        };
        bool updatedAddons = false;

        // Offer the default addons on first run only, so the ones the user uninstalls stay uninstalled
        // and nothing the user installed is ever touched.
        auto currentAddons = m_addonManager.getAddons();
        const bool firstRun = !m_addonManager.getV2DefaultsApplied();
        if (firstRun) {
            for (const auto& url : defaultAddons) {
                InstalledAddon a;
                a.transportUrl = url;
                // Only Cinemeta and Torrentio are enabled by default
                a.enabled = (url.find("cinemeta") != std::string::npos || url.find("torrentio") != std::string::npos);
                m_addonManager.addAddon(a); // no-op when already present
            }
            m_addonManager.setV2DefaultsApplied(true);
            updatedAddons = true;
        }

        bool foundLocal = false;
        for (const auto& a : currentAddons) {
            if (a.transportUrl == "local://media" || a.manifest.id == "local-media" || a.manifest.id == "local") {
                foundLocal = true;
                break;
            }
        }
        if (!foundLocal) {
            printf("Registering missing default addon: Local Media\n");
            InstalledAddon a;
            a.transportUrl = "local://media";
            a.enabled = false;
            a.manifest.id = "local-media";
            a.manifest.name = "Local Media";
            a.manifest.description = "Built-in local media player for videos stored in /switch/switchstream/videos.";
            a.manifest.version = "1.0.0";
            a.manifest.types = {"movie", "series"};
            m_addonManager.addAddon(a);
            updatedAddons = true;
        }

        if (updatedAddons) {
            m_addonManager.saveConfig(CONFIG_FILE);
        }
    }

    importAddonFile();
    loadSearchHistory();
    loadQueries(YOUTUBE_FILE, m_ytHistory);
    loadChannels();

    // QA Control: check if more than 5 stream addons are enabled on app open
    if (m_addonManager.getEnabledStreamAddonCount() > 5 &&
        !m_addonManager.getSuppressStreamAddonWarning()) {
        m_showStreamWarningPopup = true;
        m_streamWarningIndex = 0; // Focus "Cancel" by default
        printf("[App] QA Control: %d stream addons enabled (> 5). Displaying performance advisory popup.\n",
               m_addonManager.getEnabledStreamAddonCount());
    }

    // 1. Try loading cached home catalogs from disk for instant startup (< 5ms)
    std::vector<CatalogRow> cachedRows;
    if (loadHomeCache(HOME_CACHE, cachedRows)) {
        std::lock_guard<std::mutex> lock(m_homeMutex);
        m_homeCatalogs = std::move(cachedRows);
        prequeuePosters(m_homeCatalogs, 3);
        m_loadingHome = false;
        printf("[App] Instantly loaded %zu home catalog rows from disk cache!\n", m_homeCatalogs.size());
    }

    // 2. Fetch fresh home catalogs in the background (refreshed on app open)
    loadHomeCatalogs(true);
    refreshManifests();

#ifdef __SWITCH__
    // Init controller
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
#else
    // Open first available game controller on Linux simulator
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            m_gameController = SDL_GameControllerOpen(i);
            if (m_gameController) {
                printf("Connected GameController: %s\n", SDL_GameControllerName(m_gameController));
                break;
            }
        }
    }

    // Start background TorrServer for local torrent streaming
    printf("Starting background TorrServer for local torrent streaming...\n");
    system("mkdir -p ./switchstream_data/torrserver_db");
    system("./torrserver -p 8090 -d ./switchstream_data/torrserver_db > /dev/null 2>&1 &");
#endif

    // Initialize mpv player instance
    if (!m_player.init(m_window, m_renderer, m_addonManager.getHwDecode())) {
        printf("Warning: mpv player initialization failed!\n");
    }

    // Enable detailed diagnostic logging from native torrent engine
    torrent_set_log([](const char* msg) {
        printf("[TorrentLog] %s\n", msg);
    });

    return true;
}

void App::run() {
#ifdef __SWITCH__
    PadState pad;
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();
#endif

    while (m_running) {
        m_player.update();

        // Check if pending torrent playback is ready to start via mpv on the main thread
        bool shouldPlayTorrent = false;
        std::string torrentHeaders;
        {
            std::lock_guard<std::mutex> lock(m_torrentMutex);
            if (m_pendingTorrentPlay) {
                m_pendingTorrentPlay = false;
                shouldPlayTorrent = true;
                torrentHeaders = m_pendingTorrentHeaders;
            }
        }
        if (shouldPlayTorrent) {
            printf("[App] Starting mpv playback on main thread!\n");
            m_player.play("torrent://stream", torrentHeaders);
        }

        // Resume seeking once video file is loaded and duration is known
        if (m_screen == Screen::PLAYER && m_needsResume && m_player.isFileLoaded() && m_player.getDuration() > 10.0) {
            double dur = m_player.getDuration();
            double seekPos = m_resumeProgress * dur;
            if (seekPos > 3.0 && seekPos < dur - 15.0) {
                printf("[Player] Resuming playback at %.1fs (%.1f%% of %.1fs)\n", seekPos, m_resumeProgress * 100.0, dur);
                m_player.seekAbsolute(seekPos);
            }
            m_needsResume = false;
            m_resumeProgress = 0.0;
        }

        // Periodic progress save every 10 seconds while playing
        static uint32_t lastProgressSaveTime = 0;
        if (m_screen == Screen::PLAYER && SDL_GetTicks() - lastProgressSaveTime > 10000) {
            lastProgressSaveTime = SDL_GetTicks();
            if (m_player.getPosition() > 2.0 && m_player.getDuration() > 10.0) {
                saveCurrentPlaybackProgress();
            }
        }

        // If playing and finished (EOF reached after actual playback), mark finished and go back to detail screen
        if (m_screen == Screen::PLAYER && m_player.isFinished() && !TorrentStream::instance().isOpening() && !m_torrentBuffering) {
            printf("[App] Playback reached EOF, marking completed and returning to detail screen\n");
            if (!m_detailMeta.id.empty()) {
                std::string vidId = (!m_currentPlayingEpisodeId.empty()) ? m_currentPlayingEpisodeId : m_detailMeta.id;
                m_library.updateProgress(m_detailMeta.id, m_detailMeta.type, m_detailMeta.name, m_detailMeta.poster, vidId, 1.0);
                m_library.save(LIB_FILE);
            }
            m_is2xSpeed = false;
            m_rButtonDownTime = 0;
            m_rButtonLongPressed = false;
            m_player.stop();
            leavePlayer();
        }

#ifdef __SWITCH__
        if (!appletMainLoop()) break;
        padUpdate(&pad);
        u64 kDown = padGetButtonsDown(&pad);
        u64 kHeld = padGetButtons(&pad);
        u64 kUp   = padGetButtonsUp(&pad);

        // Global: + button to exit
        if (kDown & HidNpadButton_Plus) {
            m_running = false;
            break;
        }

        // Read touch state
        static bool wasTouched = false;
        static int lastTouchX = 0;
        static int lastTouchY = 0;
        static int startTouchX = 0;
        static int startTouchY = 0;
        static uint32_t touchStartTime = 0;
        static bool touchDragging = false;
        static bool touchLongPressed = false;

        HidTouchScreenState touchScreenState = {0};
        if (hidGetTouchScreenStates(&touchScreenState, 1) && touchScreenState.count > 0) {
            int touchX = touchScreenState.touches[0].x;
            int touchY = touchScreenState.touches[0].y;

            if (!wasTouched) {
                // Touch down
                startTouchX = touchX;
                startTouchY = touchY;
                m_touchStartX = touchX;
                m_touchStartY = touchY;
                m_playerTouchGesture = 0;
                lastTouchX = touchX;
                lastTouchY = touchY;
                touchStartTime = SDL_GetTicks();
                touchDragging = false;
                touchLongPressed = false;
                m_dragAccumX = 0;
                m_dragAccumY = 0;
                printf("[Touch] Down: x=%d, y=%d\n", touchX, touchY);
            } else {
                // Touch hold/drag
                int dx = touchX - lastTouchX;
                int dy = touchY - lastTouchY;
                int totalDx = touchX - startTouchX;
                int totalDy = touchY - startTouchY;

                if (!touchDragging && (abs(totalDx) > 15 || abs(totalDy) > 15)) {
                    touchDragging = true;
                    printf("[Touch] Drag started (threshold exceeded: totalDx=%d, totalDy=%d)\n", totalDx, totalDy);
                }

                if (touchDragging) {
                    handleDrag(dx, dy);
                } else if (!touchLongPressed && (SDL_GetTicks() - touchStartTime > 600)) {
                    touchLongPressed = true;
                    printf("[Touch] LongPress timer reached (>600ms)\n");
                    handleLongPress(startTouchX, startTouchY);
                }

                lastTouchX = touchX;
                lastTouchY = touchY;
            }
            wasTouched = true;
        } else {
            if (wasTouched) {
                // Touch up
                printf("[Touch] Up: start_x=%d, start_y=%d (dragging=%d, longpressed=%d)\n",
                       startTouchX, startTouchY, touchDragging, touchLongPressed);
                if (m_screen == Screen::PLAYER && m_isScrubbing) {
                    double delta = m_scrubCurrentPos - m_scrubStartPos;
                    m_player.seekAbsolute(m_scrubCurrentPos);
                    m_isScrubbing = false;
                    m_dragAccumX = 0;
                    m_dragAccumY = 0;
                    printf("[Touch] Scrub finished. Seek to %.2f (delta=%.1fs)\n", m_scrubCurrentPos, delta);
                    if (std::abs(delta) >= 1.0) {
                        triggerSkipIndicator(delta);
                    }
                } else if (!touchDragging && !touchLongPressed) {
                    handleTouch(startTouchX, startTouchY);
                }
                m_playerTouchGesture = 0;
            }
            wasTouched = false;
        }

        if (m_screen != Screen::PLAYER) kDown = navigationInput(kDown, kHeld);
        handleInputForPad(kDown, kHeld, kUp);
#else
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                m_running = false;
                break;
            }
            // Handle mouse button clicks / touch simulations
            else if (event.type == SDL_MOUSEBUTTONDOWN) {
                m_mouseDown = true;
                m_startMouseX = event.button.x;
                m_startMouseY = event.button.y;
                m_touchStartX = event.button.x;
                m_touchStartY = event.button.y;
                m_playerTouchGesture = 0;
                m_lastMouseX = event.button.x;
                m_lastMouseY = event.button.y;
                m_mouseStartTime = SDL_GetTicks();
                m_mouseDragging = false;
                m_mouseLongPressed = false;
                m_dragAccumX = 0;
                m_dragAccumY = 0;
                printf("[Mouse] Down: x=%d, y=%d\n", event.button.x, event.button.y);
            }
            else if (event.type == SDL_MOUSEMOTION) {
                if (m_mouseDown) {
                    int mouseX = event.motion.x;
                    int mouseY = event.motion.y;
                    int dx = mouseX - m_lastMouseX;
                    int dy = mouseY - m_lastMouseY;
                    int totalDx = mouseX - m_startMouseX;
                    int totalDy = mouseY - m_startMouseY;

                    if (!m_mouseDragging && (abs(totalDx) > 15 || abs(totalDy) > 15)) {
                        m_mouseDragging = true;
                        printf("[Mouse] Drag started (threshold exceeded: totalDx=%d, totalDy=%d)\n", totalDx, totalDy);
                    }

                    if (m_mouseDragging) {
                        handleDrag(dx, dy);
                    }

                    m_lastMouseX = mouseX;
                    m_lastMouseY = mouseY;
                }
            }
            else if (event.type == SDL_MOUSEBUTTONUP) {
                if (m_mouseDown) {
                    printf("[Mouse] Up: start_x=%d, start_y=%d (dragging=%d, longpressed=%d)\n",
                           m_startMouseX, m_startMouseY, m_mouseDragging, m_mouseLongPressed);
                    if (m_screen == Screen::PLAYER && m_isScrubbing) {
                        double delta = m_scrubCurrentPos - m_scrubStartPos;
                        m_player.seekAbsolute(m_scrubCurrentPos);
                        m_isScrubbing = false;
                        m_dragAccumX = 0;
                        m_dragAccumY = 0;
                        printf("[Mouse] Scrub finished. Seek to %.2f (delta=%.1fs)\n", m_scrubCurrentPos, delta);
                        if (std::abs(delta) >= 1.0) {
                            triggerSkipIndicator(delta);
                        }
                    } else if (!m_mouseDragging && !m_mouseLongPressed) {
                        handleTouch(m_startMouseX, m_startMouseY);
                    }
                    m_playerTouchGesture = 0;
                    m_mouseDown = false;
                }
            }
            // Handle hotplugging controllers
            else if (event.type == SDL_CONTROLLERDEVICEADDED) {
                if (!m_gameController) {
                    m_gameController = SDL_GameControllerOpen(event.cdevice.which);
                    if (m_gameController) {
                        printf("Controller plugged in: %s\n", SDL_GameControllerName(m_gameController));
                    }
                }
            }
            else if (event.type == SDL_CONTROLLERDEVICEREMOVED) {
                if (m_gameController && event.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(m_gameController))) {
                    SDL_GameControllerClose(m_gameController);
                    m_gameController = nullptr;
                    printf("Controller disconnected.\n");
                }
            }
            // Handle gamepad buttons
            else if (event.type == SDL_CONTROLLERBUTTONDOWN) {
                u64 key = 0;
                switch (event.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:   key |= HidNpadButton_Down; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_UP:     key |= HidNpadButton_Up; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:   key |= HidNpadButton_Left; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:  key |= HidNpadButton_Right; break;
                    case SDL_CONTROLLER_BUTTON_A:           key |= HidNpadButton_A; break;
                    case SDL_CONTROLLER_BUTTON_B:           key |= HidNpadButton_B; break;
                    case SDL_CONTROLLER_BUTTON_X:           key |= HidNpadButton_X; break;
                    case SDL_CONTROLLER_BUTTON_Y:           key |= HidNpadButton_Y; break;
                    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:key |= HidNpadButton_L; break;
                    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:key |= HidNpadButton_R; break;
                    case SDL_CONTROLLER_BUTTON_BACK:        key |= HidNpadButton_Minus; break;
                    case SDL_CONTROLLER_BUTTON_START:
                        if (m_screen == Screen::PLAYER) {
                            saveCurrentPlaybackProgress();
                            m_player.stop();
                            leavePlayer();
                        } else {
                            m_running = false;
                        }
                        break;
                }
                if (key != 0) {
                    handleInputForPad(key, key, 0);
                }
            }
            else if (event.type == SDL_CONTROLLERBUTTONUP) {
                u64 key = 0;
                switch (event.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:key |= HidNpadButton_R; break;
                    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: key |= HidNpadButton_L; break;
                }
                if (key != 0) {
                    handleInputForPad(0, 0, key);
                }
            }
            // Handle keyboard keys
            else if (event.type == SDL_KEYDOWN) {
                u64 key = 0;
                switch (event.key.keysym.sym) {
                    case SDLK_DOWN:     key |= HidNpadButton_Down; break;
                    case SDLK_UP:       key |= HidNpadButton_Up; break;
                    case SDLK_LEFT:     key |= HidNpadButton_Left; break;
                    case SDLK_RIGHT:    key |= HidNpadButton_Right; break;
                    case SDLK_RETURN:
                    case SDLK_SPACE:    key |= HidNpadButton_A; break;
                    case SDLK_ESCAPE:
                    case SDLK_BACKSPACE:key |= HidNpadButton_B; break;
                    case SDLK_F10:      m_running = false; break;
                    case SDLK_q:        key |= HidNpadButton_ZL; break;
                    case SDLK_w:        key |= HidNpadButton_ZR; break;
                    case SDLK_MINUS:    key |= HidNpadButton_Minus; break;
                    case SDLK_s:        key |= HidNpadButton_Y; break;
                    case SDLK_b:
                    case SDLK_x:        key |= HidNpadButton_X; break;
                    case SDLK_l:        key |= HidNpadButton_L; break;
                    case SDLK_r:
                    case SDLK_a:        key |= HidNpadButton_R; break;
                }
                if (key != 0) {
                    const u64 dpad = HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right;
                    if (event.key.repeat == 0 || (m_screen != Screen::PLAYER && (key & dpad))) {
                        handleInputForPad(key, key, 0);
                    } else {
                        handleInputForPad(0, key, 0);
                    }
                }
            }
            else if (event.type == SDL_KEYUP) {
                u64 key = 0;
                switch (event.key.keysym.sym) {
                    case SDLK_r:
                    case SDLK_a:        key |= HidNpadButton_R; break;
                    case SDLK_l:        key |= HidNpadButton_L; break;
                }
                if (key != 0) {
                    handleInputForPad(0, 0, key);
                }
            }
        }
        if (m_mouseDown && !m_mouseDragging && !m_mouseLongPressed) {
            if (SDL_GetTicks() - m_mouseStartTime > 600) {
                m_mouseLongPressed = true;
                printf("[Mouse] LongPress timer reached (>600ms)\n");
                handleLongPress(m_startMouseX, m_startMouseY);
            }
        }
        static Screen lastScreen = Screen::HOME;
        if (m_screen != lastScreen) {
            printf("[Screen] Transition: %d -> %d\n", (int)lastScreen, (int)m_screen);
            lastScreen = m_screen;
        }
#endif

        render();
    }
}

void App::handleInputForPad(u64 kDown, u64 kHeld, u64 kUp) {
    switch (m_screen) {
    case Screen::PLAYER: {
        uint32_t now = SDL_GetTicks();

        // 1. Modal overlay menus (Subtitles, Audio tracks, Quality selection)
        if (m_showSubList) {
            if (kDown) {
                m_osdShowTime = now;
                if (m_subAddonMode) {
                    if (m_subAddonLoading.load()) {
                        if (kDown & HidNpadButton_B) {
                            cancelAddonSubtitle();
                        }
                    } else {
                        std::vector<Subtitle> localSubs;
                        {
                            std::lock_guard<std::mutex> lock(m_subMutex);
                            localSubs = m_addonSubtitles;
                        }
                        if (localSubs.empty()) {
                            if (kDown & (HidNpadButton_B | HidNpadButton_A)) {
                                cancelAddonSubtitle();
                            }
                        } else {
                            if (kDown & HidNpadButton_Up) {
                                m_subAddonIndex = std::clamp(m_subAddonIndex - 1, 0, (int)localSubs.size() - 1);
                            }
                            else if (kDown & HidNpadButton_Down) {
                                m_subAddonIndex = std::clamp(m_subAddonIndex + 1, 0, (int)localSubs.size() - 1);
                            }
                            else if (kDown & HidNpadButton_A) {
                                applyAddonSubtitle(localSubs[m_subAddonIndex]);
                            }
                            else if (kDown & HidNpadButton_B) {
                                cancelAddonSubtitle();
                            }
                        }
                    }
                } else {
                    auto tracks = m_player.getSubtitleTracks();
                    int totalItems = 1 + (int)tracks.size();
                    if (kDown & HidNpadButton_Up) {
                        m_subListIndex = std::clamp(m_subListIndex - 1, 0, totalItems - 1);
                    }
                    else if (kDown & HidNpadButton_Down) {
                        m_subListIndex = std::clamp(m_subListIndex + 1, 0, totalItems - 1);
                    }
                    else if (kDown & HidNpadButton_A) {
                        if (m_subListIndex == 0) {
                            fetchAddonSubtitles();
                        } else {
                            int trackIdx = m_subListIndex - 1;
                            if (trackIdx >= 0 && trackIdx < (int)tracks.size()) {
                                m_player.setSubtitleTrack(tracks[trackIdx].id);
                            }
                            m_showSubList = false;
                        }
                    }
                    else if (kDown & HidNpadButton_B) {
                        m_showSubList = false;
                    }
                }
            }
            break;
        }

        if (m_showAudioList) {
            if (kDown) {
                m_osdShowTime = now;
                auto tracks = m_player.getAudioTracks();
                if (kDown & HidNpadButton_Up) {
                    m_audioListIndex = std::clamp(m_audioListIndex - 1, 0, (int)tracks.size() - 1);
                }
                else if (kDown & HidNpadButton_Down) {
                    m_audioListIndex = std::clamp(m_audioListIndex + 1, 0, (int)tracks.size() - 1);
                }
                else if (kDown & HidNpadButton_A) {
                    if (!tracks.empty()) {
                        m_player.setAudioTrack(tracks[m_audioListIndex].id);
                    }
                    m_showAudioList = false;
                }
                else if (kDown & HidNpadButton_B) {
                    m_showAudioList = false;
                }
            }
            break;
        }

        if (m_showQualityList) {
            if (kDown) {
                m_osdShowTime = now;
                std::vector<Stream> localStreams;
                {
                    std::lock_guard<std::mutex> lock(m_streamsMutex);
                    localStreams = m_detailStreams;
                }
                if (kDown & HidNpadButton_Up) {
                    m_qualityListIndex = std::clamp(m_qualityListIndex - 1, 0, (int)localStreams.size() - 1);
                }
                else if (kDown & HidNpadButton_Down) {
                    m_qualityListIndex = std::clamp(m_qualityListIndex + 1, 0, (int)localStreams.size() - 1);
                }
                else if (kDown & HidNpadButton_A) {
                    if (!localStreams.empty()) {
                        playStream(localStreams[m_qualityListIndex]);
                    }
                    m_showQualityList = false;
                }
                else if (kDown & HidNpadButton_B) {
                    m_showQualityList = false;
                }
            }
            break;
        }

        // 2. Error handling state exit
        bool isPlayerErr = m_torrentFailed || m_player.hasError() ||
                           (TorrentStream::instance().isActive() == false && !TorrentStream::instance().isOpening() && !m_lastPlayingMagnet.empty());
        if (isPlayerErr) {
            if (kDown & (HidNpadButton_B | HidNpadButton_A | HidNpadButton_Plus | HidNpadButton_X | HidNpadButton_Y)) {
                printf("[App] Returning to DETAIL from player error state\n");
                m_is2xSpeed = false;
                m_rButtonDownTime = 0;
                m_rButtonLongPressed = false;
                m_player.setSpeed(1.0);
                m_torrentBuffering = false;
                m_torrentFailed = false;
                m_lastPlayingMagnet.clear();
                {
                    std::lock_guard<std::mutex> lock(m_torrentMutex);
                    m_torrentPollingActive = false;
                    m_pendingTorrentPlay = false;
                }
                if (m_torrentPollingThread.joinable()) {
                    m_torrentPollingThread.join();
                }
                m_player.stop();
                leavePlayer();
                break;
            }
        }

        // 3. Back button (B): return to DETAIL immediately
        if (kDown & HidNpadButton_B) {
            printf("[App] B button pressed: stopping playback and returning to DETAIL\n");
            m_is2xSpeed = false;
            m_rButtonDownTime = 0;
            m_rButtonLongPressed = false;
            m_player.setSpeed(1.0);
            m_torrentBuffering = false;
            m_lastPlayingMagnet.clear();
            {
                std::lock_guard<std::mutex> lock(m_torrentMutex);
                m_torrentPollingActive = false;
                m_pendingTorrentPlay = false;
            }
            if (m_torrentPollingThread.joinable()) {
                m_torrentPollingThread.join();
            }
            saveCurrentPlaybackProgress();
            m_player.stop();
            leavePlayer();
            break;
        }

        // 4. Long Press R / ZR for 2X Speed & Short Click for +5s Skip (NO player OSD)
        if (kDown & (HidNpadButton_R | HidNpadButton_ZR)) {
            m_rButtonDownTime = now;
            m_rButtonLongPressed = false;
        }

        if (kHeld & (HidNpadButton_R | HidNpadButton_ZR)) {
            if (m_rButtonDownTime > 0 && !m_rButtonLongPressed && (now - m_rButtonDownTime >= 300)) {
                m_rButtonLongPressed = true;
                m_is2xSpeed = true;
                m_player.setSpeed(2.0);
                printf("[Player] 2X Speed engaged (held >= 300ms)\n");
            }
        }

        if (kUp & (HidNpadButton_R | HidNpadButton_ZR)) {
            if (m_is2xSpeed || m_rButtonLongPressed) {
                m_is2xSpeed = false;
                m_rButtonLongPressed = false;
                m_player.setSpeed(1.0);
                printf("[Player] 2X Speed disengaged -> restored 1.0X\n");
            } else if (m_rButtonDownTime > 0 && (now - m_rButtonDownTime < 300)) {
                // Short click: skip 5s forward (show skip indicator)
                m_player.seek(5.0);
                triggerSkipIndicator(5.0);
                printf("[Player] R clicked -> seek +5s\n");
            }
            m_rButtonDownTime = 0;
        }

        // 5. L button: skip 5s to prev
        if (kDown & HidNpadButton_L) {
            m_player.seek(-5.0);
            triggerSkipIndicator(-5.0);
            printf("[Player] L clicked -> seek -5s\n");
        }

        // 6. D-Pad Left: skip 5s to prev
        if (kDown & HidNpadButton_Left) {
            m_player.seek(-5.0);
            triggerSkipIndicator(-5.0);
            printf("[Player] Left clicked -> seek -5s\n");
        }

        // 7. D-Pad Right: skip 5s to right
        if (kDown & HidNpadButton_Right) {
            m_player.seek(5.0);
            triggerSkipIndicator(5.0);
            printf("[Player] Right clicked -> seek +5s\n");
        }

        // 8. A button: toggle play/pause (no OSD)
        if (kDown & HidNpadButton_A) {
            m_player.togglePlay();
            printf("[Player] A clicked -> toggle play/pause (no OSD)\n");
        }

        // 9. ZL button: Quality / Stream switcher (opens overlay)
        if (kDown & HidNpadButton_ZL) {
            m_showQualityList = true;
            m_qualityListIndex = m_detailStreamIndex;
            m_osdShowTime = now;
        }

        // 10. Volume controls
        if (kDown & HidNpadButton_Up) {
            m_player.changeVolume(5.0);
            m_volumeShowTime = now;
        }
        else if (kDown & HidNpadButton_Down) {
            m_player.changeVolume(-5.0);
            m_volumeShowTime = now;
        }

        // 11. Overlays (Y for Subtitles, X for Audio tracks)
        if (kDown & HidNpadButton_Y) {
            m_showSubList = true;
            m_subListIndex = 0;
            auto tracks = m_player.getSubtitleTracks();
            for (int i = 0; i < (int)tracks.size(); i++) {
                if (tracks[i].selected) {
                    m_subListIndex = i;
                    break;
                }
            }
            m_osdShowTime = now;
        }
        else if (kDown & HidNpadButton_X) {
            m_showAudioList = true;
            m_audioListIndex = 0;
            auto tracks = m_player.getAudioTracks();
            for (int i = 0; i < (int)tracks.size(); i++) {
                if (tracks[i].selected) {
                    m_audioListIndex = i;
                    break;
                }
            }
            m_osdShowTime = now;
        }

        break;
    }

    default:
        if (kDown) handleUiInput(kDown);
        break;
    }
}

void App::handleTouch(int x, int y) {
    if (x < 0 || x >= SCREEN_W || y < 0 || y >= SCREEN_H) return;

    switch (m_screen) {
    case Screen::PLAYER: {
        double pos = m_player.getPosition();
        bool isPlayerErr = m_torrentFailed || m_player.hasError() ||
                           (TorrentStream::instance().isActive() == false && !TorrentStream::instance().isOpening() && !m_lastPlayingMagnet.empty());
        if (isPlayerErr) {
            printf("[Touch] Tap on player error screen: returning to DETAIL\n");
            m_torrentBuffering = false;
            m_torrentFailed = false;
            m_lastPlayingMagnet.clear();
            {
                std::lock_guard<std::mutex> lock(m_torrentMutex);
                m_torrentPollingActive = false;
                m_pendingTorrentPlay = false;
            }
            if (m_torrentPollingThread.joinable()) {
                m_torrentPollingThread.join();
            }
            m_player.stop();
            leavePlayer();
            return;
        }

        if (pos <= 0.01 || m_torrentBuffering) {
            // Loading screen: back button touch handler
            int cardY = SCREEN_H/2 - 170;
            int cardH = 340;
            int btnW = 240;
            int btnH = 36;
            int btnX = SCREEN_W/2 - btnW/2;
            int btnY = cardY + cardH - 55;
            if (x >= btnX && x <= btnX + btnW && y >= btnY && y <= btnY + btnH) {
                m_torrentBuffering = false;
                m_lastPlayingMagnet.clear();
                {
                    std::lock_guard<std::mutex> lock(m_torrentMutex);
                    m_torrentPollingActive = false;
                    m_pendingTorrentPlay = false;
                }
                if (m_torrentPollingThread.joinable()) {
                    m_torrentPollingThread.join();
                }
                m_player.stop();
                leavePlayer();
            }
            return;
        }

        uint32_t now = SDL_GetTicks();

        // 1. Check Subtitle / Audio list overlays touch events first
        if (m_showSubList) {
            int subW = 560;
            int subH = 430;
            int subX = SCREEN_W/2 - subW/2;
            int subY = SCREEN_H/2 - subH/2;

            if (x < subX || x > subX + subW || y < subY || y > subY + subH) {
                // Click outside closes dialog
                if (m_subAddonMode) {
                    cancelAddonSubtitle();
                } else {
                    m_showSubList = false;
                }
                m_osdShowTime = now;
                return;
            }

            if (m_subAddonMode) {
                if (m_subAddonLoading.load()) {
                    cancelAddonSubtitle();
                    m_osdShowTime = now;
                    return;
                }

                std::vector<Subtitle> localSubs;
                {
                    std::lock_guard<std::mutex> lock(m_subMutex);
                    localSubs = m_addonSubtitles;
                }

                if (localSubs.empty()) {
                    cancelAddonSubtitle();
                    m_osdShowTime = now;
                    return;
                }

                int maxVis = 6;
                int startIdx = 0;
                if (m_subAddonIndex >= maxVis) startIdx = m_subAddonIndex - maxVis + 1;

                int rowY = subY + 80;
                for (int i = startIdx; i < (int)localSubs.size() && i < startIdx + maxVis; i++) {
                    if (x >= subX + 24 && x <= subX + subW - 24 && y >= rowY && y <= rowY + 44) {
                        m_subAddonIndex = i;
                        applyAddonSubtitle(localSubs[i]);
                        m_osdShowTime = now;
                        return;
                    }
                    rowY += 50;
                }
            } else {
                // Option 0: Add subtitle from addon button
                int btnAddY = subY + 58;
                if (x >= subX + 24 && x <= subX + subW - 24 && y >= btnAddY && y <= btnAddY + 44) {
                    fetchAddonSubtitles();
                    m_osdShowTime = now;
                    return;
                }

                auto tracks = m_player.getSubtitleTracks();
                int maxVis = 5;
                int startIdx = 0;
                if (m_subListIndex > 0) {
                    int trackSelected = m_subListIndex - 1;
                    if (trackSelected >= maxVis) startIdx = trackSelected - maxVis + 1;
                }

                int rowY = subY + 138;
                for (int i = startIdx; i < (int)tracks.size() && i < startIdx + maxVis; i++) {
                    if (x >= subX + 24 && x <= subX + subW - 24 && y >= rowY && y <= rowY + 42) {
                        m_subListIndex = 1 + i;
                        m_player.setSubtitleTrack(tracks[i].id);
                        m_showSubList = false;
                        printf("[Touch] Subtitle track %d selected via click\n", tracks[i].id);
                        m_osdShowTime = now;
                        return;
                    }
                    rowY += 48;
                }
            }
            return;
        }

        if (m_showAudioList) {
            int audW = 480;
            int audH = 400;
            int audX = SCREEN_W/2 - audW/2;
            int audY = SCREEN_H/2 - audH/2;

            if (x >= audX && x <= audX + audW && y >= audY && y <= audY + audH) {
                auto tracks = m_player.getAudioTracks();
                int maxVis = 6;
                int startIdx = 0;
                if (m_audioListIndex >= maxVis) startIdx = m_audioListIndex - maxVis + 1;
                
                int rowY = audY + 65;
                for (int i = startIdx; i < (int)tracks.size() && i < startIdx + maxVis; i++) {
                    if (x >= audX + 20 && x <= audX + audW - 20 && y >= rowY && y <= rowY + 42) {
                        m_player.setAudioTrack(tracks[i].id);
                        m_showAudioList = false;
                        printf("[Touch] Audio track %d selected via click\n", tracks[i].id);
                        m_osdShowTime = now;
                        return;
                    }
                    rowY += 48;
                }
            } else {
                // Click outside closes the dialog
                m_showAudioList = false;
                m_osdShowTime = now;
            }
            return;
        }

        if (m_showQualityList) {
            int qualW = 640;
            int qualH = 420;
            int qualX = SCREEN_W/2 - qualW/2;
            int qualY = SCREEN_H/2 - qualH/2;

            if (x >= qualX && x <= qualX + qualW && y >= qualY && y <= qualY + qualH) {
                std::vector<Stream> localStreams;
                {
                    std::lock_guard<std::mutex> lock(m_streamsMutex);
                    localStreams = m_detailStreams;
                }
                int maxVis = 7;
                int startIdx = 0;
                if (m_qualityListIndex >= maxVis) startIdx = m_qualityListIndex - maxVis + 1;

                int rowY = qualY + 65;
                for (int i = startIdx; i < (int)localStreams.size() && i < startIdx + maxVis; i++) {
                    if (x >= qualX + 20 && x <= qualX + qualW - 20 && y >= rowY && y <= rowY + 42) {
                        m_qualityListIndex = i;
                        m_showQualityList = false;
                        printf("[Touch] Quality stream %d selected\n", i);
                        playStream(localStreams[i]);
                        m_osdShowTime = now;
                        return;
                    }
                    rowY += 48;
                }
            } else {
                // Click outside closes quality list
                m_showQualityList = false;
                m_osdShowTime = now;
            }
            return;
        }

        // Check if user tapped Cancel / Back during loading or buffering
        if (m_player.getPosition() <= 0.01 || m_torrentBuffering) {
            int cardY = SCREEN_H/2 - 170;
            int cardH = 340;
            int btnW = 240;
            int btnH = 36;
            int btnX = SCREEN_W/2 - btnW/2;
            int btnY = cardY + cardH - 55;
            if (x >= btnX && x <= btnX + btnW && y >= btnY && y <= btnY + btnH) {
                printf("[Touch] Cancel / Back tapped during stream loading\n");
                m_torrentBuffering = false;
                m_lastPlayingMagnet.clear();
                {
                    std::lock_guard<std::mutex> lock(m_torrentMutex);
                    m_torrentPollingActive = false;
                }
                m_player.stop();
                leavePlayer();
                return;
            }
        }

        // 2. Check Double Tap
        if (now - m_lastTapTime < 350) {
            // Double tap detected!
            m_lastTapTime = 0; // prevent triple tap
            if (x < SCREEN_W / 3) {
                m_player.seek(-10.0);
                triggerSkipIndicator(-10.0);
                printf("[Touch] Double Tap: Seek -10s\n");
            } else if (x > 2 * SCREEN_W / 3) {
                m_player.seek(10.0);
                triggerSkipIndicator(10.0);
                printf("[Touch] Double Tap: Seek +10s\n");
            } else {
                m_player.togglePlay();
                printf("[Touch] Double Tap: Play/Pause\n");
            }
            m_osdShowTime = now;
            return;
        }
        m_lastTapTime = now;

        // 3. Normal OSD wake up check
        bool wasOsdVisible = (now - m_osdShowTime < 4000);
        m_osdShowTime = now;
        if (!wasOsdVisible) {
            return;
        }

        int panelW = 1000;
        int panelH = 120;
        int panelX = (SCREEN_W - panelW) / 2;
        int panelY = SCREEN_H - panelH - 30;
        int ctrlY = panelY + 56;

        int btnBackW = 60;
        int btnSeekLW = 80;
        int btnPlayW = 110;
        int btnSeekRW = 80;
        int btnSubW = 60;
        int btnAudW = 60;
        int btnGap = 20;

        int totalRowW = btnBackW + btnSeekLW + btnPlayW + btnSeekRW + btnSubW + btnAudW + (5 * btnGap);
        int rowStartX = panelX + (panelW - totalRowW) / 2;

        int backX = rowStartX;
        int seekLX = backX + btnBackW + btnGap;
        int pillX = seekLX + btnSeekLW + btnGap;
        int seekRX = pillX + btnPlayW + btnGap;
        int utilX = seekRX + btnSeekRW + btnGap;
        int audX = utilX + btnSubW + btnGap;

        int barX = panelX + 30;
        int barY = panelY + 26;
        int barW = panelW - 60;

        if (y >= barY - 15 && y <= barY + 25 && x >= barX && x <= barX + barW) {
            double duration = m_player.getDuration();
            if (duration > 0.0) {
                double pct = (double)(x - barX) / barW;
                if (pct < 0.0) pct = 0.0;
                if (pct > 1.0) pct = 1.0;
                double targetPos = pct * duration;
                double delta = targetPos - m_player.getPosition();
                m_player.seekAbsolute(targetPos);
                if (std::abs(delta) >= 1.0) {
                    triggerSkipIndicator(delta);
                }
            }
            return;
        }

        if (y >= ctrlY && y <= ctrlY + 30) {
            if (x >= backX && x <= backX + btnBackW) {
                m_torrentBuffering = false;
                m_lastPlayingMagnet.clear();
                {
                    std::lock_guard<std::mutex> lock(m_torrentMutex);
                    m_torrentPollingActive = false;
                }
                saveCurrentPlaybackProgress();
                m_player.stop();
                leavePlayer();
                return;
            }
            else if (x >= seekLX && x <= seekLX + btnSeekLW) {
                m_player.seek(-10.0);
                triggerSkipIndicator(-10.0);
            }
            else if (x >= pillX && x <= pillX + btnPlayW) {
                m_player.togglePlay();
            }
            else if (x >= seekRX && x <= seekRX + btnSeekRW) {
                m_player.seek(10.0);
                triggerSkipIndicator(10.0);
            }
            else if (x >= utilX && x <= utilX + btnSubW) {
                m_showSubList = true;
                m_subListIndex = 0;
                auto tracks = m_player.getSubtitleTracks();
                for (int i = 0; i < (int)tracks.size(); i++) {
                    if (tracks[i].selected) {
                        m_subListIndex = i;
                        break;
                    }
                }
                printf("[Touch] Subtitle menu opened\n");
            }
            else if (x >= audX && x <= audX + btnAudW) {
                m_showAudioList = true;
                m_audioListIndex = 0;
                auto tracks = m_player.getAudioTracks();
                for (int i = 0; i < (int)tracks.size(); i++) {
                    if (tracks[i].selected) {
                        m_audioListIndex = i;
                        break;
                    }
                }
                printf("[Touch] Audio menu opened\n");
            } else {
                m_osdShowTime = 0; // Tapped in button row but not on a button
            }
        } else {
            m_osdShowTime = 0; // Tapped completely outside scrubber and buttons
        }
        break;
    }

    default:
        activateHit(x, y, false);
        break;
    }
}

void App::render() {
    // Process downloaded poster images from background threads (budget max 3 per frame to prevent frame drops)
    std::vector<DownloadedImage> localQueue;
    {
        std::lock_guard<std::mutex> lock(m_downloadedMutex);
        size_t count = std::min<size_t>(m_downloadedQueue.size(), 3);
        if (count > 0) {
            localQueue.insert(localQueue.end(),
                              std::make_move_iterator(m_downloadedQueue.begin()),
                              std::make_move_iterator(m_downloadedQueue.begin() + count));
            m_downloadedQueue.erase(m_downloadedQueue.begin(), m_downloadedQueue.begin() + count);
        }
    }
    for (const auto& img : localQueue) {
        SDL_Texture* tex = m_imageCache->store(imageKey(img.url, img.maxW), img.data.data(), img.data.size(), img.maxW);
        std::lock_guard<std::mutex> lock(m_downloadedMutex);
        m_loadingPosters.erase(img.url);
        if (!tex) {
            m_failedPosters.insert(img.url);
            std::string cacheFile = getDiskCachePath(img.url);
            if (!cacheFile.empty()) {
                std::remove(cacheFile.c_str());
            }
        }
    }

    if (m_screen == Screen::PLAYER) {
        renderPlayer();
        trimTextCache();
        return;
    }

    renderUi();
    SDL_RenderPresent(m_renderer);
    trimTextCache();
}

static std::string formatTime(double seconds) {
    if (seconds < 0.0) seconds = 0.0;
    int h = (int)(seconds / 3600);
    int m = (int)((seconds - h * 3600) / 60);
    int s = (int)seconds % 60;
    char buf[64];
    if (h > 0) {
        snprintf(buf, sizeof(buf), "%02d:%02d:%02d", h, m, s);
    } else {
        snprintf(buf, sizeof(buf), "%02d:%02d", m, s);
    }
    return buf;
}

// Helper to directly resolve an IMDB ID from Cinemeta via a single, lightweight HTTP query
static std::string resolveImdbIdFromCinemeta(HttpClient& http, const std::string& type, const std::string& title) {
    if (title.empty()) return "";

    std::string cleanTitle = title;
    size_t paren = cleanTitle.find('(');
    if (paren != std::string::npos && paren > 0) {
        cleanTitle = cleanTitle.substr(0, paren);
    }
    while (!cleanTitle.empty() && (cleanTitle.back() == ' ' || cleanTitle.back() == '\t')) {
        cleanTitle.pop_back();
    }
    while (!cleanTitle.empty() && (cleanTitle.front() == ' ' || cleanTitle.front() == '\t')) {
        cleanTitle.erase(cleanTitle.begin());
    }
    if (cleanTitle.empty()) cleanTitle = title;

    std::string encoded;
    for (char c : cleanTitle) {
        if (c == ' ') encoded += "%20";
        else if (c == '&') encoded += "%26";
        else if (c == '=') encoded += "%3D";
        else if (c == '/') encoded += "%2F";
        else encoded += c;
    }

    std::string catType = (type == "movie") ? "movie" : "series";
    std::string url = "https://v3-cinemeta.strem.io/catalog/" + catType + "/top/search=" + encoded + ".json";

    auto resp = http.get(url, 15);
    if (!resp.ok() || resp.body.empty()) return "";

    rapidjson::Document doc;
    doc.Parse(resp.body.c_str());
    if (!doc.HasParseError() && doc.IsObject() && doc.HasMember("metas") && doc["metas"].IsArray()) {
        for (auto& m : doc["metas"].GetArray()) {
            if (m.IsObject() && m.HasMember("id") && m["id"].IsString()) {
                std::string resId = m["id"].GetString();
                if (resId.rfind("tt", 0) == 0) {
                    return resId;
                }
            }
        }
    }

    return "";
}

void App::fetchAddonSubtitles() {
    m_wasPlayingBeforeSubSearch = !m_player.isPaused();
    m_player.pause();
    m_subAddonMode = true;
    m_subAddonLoading = true;
    {
        std::lock_guard<std::mutex> lock(m_subMutex);
        m_addonSubtitles.clear();
    }
    m_subAddonIndex = 0;

    if (m_subSearchThread.joinable()) {
        m_subSearchThread.join();
    }

    int currentGen = ++m_subSearchGen;
    std::string type = m_currentPlayingType.empty() ? m_detailMeta.type : m_currentPlayingType;
    std::string id = m_currentPlayingId.empty() ? m_detailMeta.id : m_currentPlayingId;
    std::string title = m_detailMeta.name;

    m_subSearchThread = std::thread([this, type, id, title, currentGen]() {
        printf("[Subtitles] Fetching addon subtitles for type='%s', id='%s', title='%s'\n",
               type.c_str(), id.c_str(), title.c_str());

        std::vector<Subtitle> subs;

        // If ID already starts with "tt", query subtitle addons directly
        if (type == "youtube") {
            // Subtitle addons only know movies and series
        } else if (id.rfind("tt", 0) == 0) {
            subs = m_addonManager.getAllSubtitles(type, id);
        } else {
            // Non-IMDb ID (e.g. "kisskh:...", "kitsu:..."):
            // OpenSubtitles requires IMDb IDs. Resolve via Cinemeta!
            std::string imdbId = resolveImdbIdFromCinemeta(m_http, type, title);
            if (!imdbId.empty()) {
                std::string targetId = imdbId;
                if (type == "series") {
                    int s = 1, e = 1;
                    if (const Video* ep = currentEpisode()) {
                        s = ep->season;
                        e = ep->episode;
                        if (s <= 0) s = 1;
                        if (e <= 0) e = 1;
                    }
                    targetId += ":" + std::to_string(s) + ":" + std::to_string(e);
                }
                printf("[Subtitles] Resolved IMDB ID for '%s': '%s', querying OpenSubtitles...\n",
                       title.c_str(), targetId.c_str());
                subs = m_addonManager.getAllSubtitles(type, targetId);
            }

            // If still empty, check other addons with original ID
            if (subs.empty()) {
                subs = m_addonManager.getAllSubtitles(type, id);
            }
        }

        if (m_subSearchGen.load() == currentGen) {
            std::lock_guard<std::mutex> lock(m_subMutex);
            m_addonSubtitles = std::move(subs);
            m_subAddonLoading = false;
            printf("[Subtitles] Found %zu addon subtitles\n", m_addonSubtitles.size());
        }
    });
}

void App::applyAddonSubtitle(const Subtitle& sub) {
    printf("[Subtitles] Downloading & applying subtitle: %s (url: %s)\n",
           sub.lang.c_str(), sub.url.c_str());

    std::string subDir;
#ifdef __SWITCH__
    subDir = "sdmc:/switch/switchstream";
#else
    subDir = "switchstream_data";
#endif
    std::string subPath = subDir + "/addon_sub.srt";

    auto resp = m_http.get(sub.url, 20);
    if (resp.ok() && !resp.body.empty()) {
        FILE* f = fopen(subPath.c_str(), "wb");
        if (f) {
            fwrite(resp.body.data(), 1, resp.body.size(), f);
            fclose(f);
            m_player.addSubtitle(subPath, sub.lang);
        } else {
            m_player.addSubtitle(sub.url, sub.lang);
        }
    } else {
        m_player.addSubtitle(sub.url, sub.lang);
    }

    m_subAddonMode = false;
    m_showSubList = false;
    if (m_wasPlayingBeforeSubSearch) {
        m_player.resume();
    }
}

void App::cancelAddonSubtitle() {
    m_subSearchGen++;
    m_subAddonLoading = false;
    m_subAddonMode = false;
    m_showSubList = false;
    if (m_wasPlayingBeforeSubSearch) {
        m_player.resume();
    }
}


struct StreamCardDisplay {
    std::string line1;
    std::string line2;
};

static StreamCardDisplay formatStreamCard(const Stream& s) {
    std::string sizeStr;
    std::string seedersStr;
    std::string providerStr;
    std::string qualityStr;
    std::string cleanNameStr;

    // 1. Parse s.name (often "AddonName\nQuality" or "Quality")
    std::vector<std::string> nameLines;
    {
        std::stringstream ss(s.name);
        std::string line;
        while (std::getline(ss, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            while (!line.empty() && line.front() == ' ') line.erase(line.begin());
            if (!line.empty()) nameLines.push_back(line);
        }
    }

    std::string addonFromField;
    if (!nameLines.empty()) {
        addonFromField = nameLines[0];
        if (addonFromField.size() >= 2 && addonFromField.front() == '[' && addonFromField.back() == ']') {
            addonFromField = addonFromField.substr(1, addonFromField.size() - 2);
        }
        if (nameLines.size() > 1) {
            std::string sub = nameLines[1];
            std::string lowAddon = addonFromField;
            for (char& c : lowAddon) c = (char)tolower((unsigned char)c);
            if (lowAddon.find("yastream") != std::string::npos) {
                if (sub == "kisskh") providerStr = "KissKH";
                else if (sub == "onetouchtv") providerStr = "OneTouchTV";
                else if (sub == "kkphim") providerStr = "KKPhim";
                else if (sub == "ophim") providerStr = "OPhim";
                else if (sub == "idrama") providerStr = "iDrama";
                else if (sub == "mkvdrama") providerStr = "MKVDrama";
                else providerStr = sub;
                qualityStr.clear();
            } else {
                qualityStr = sub;
            }
        } else {
            if (nameLines[0].find("1080p") != std::string::npos ||
                nameLines[0].find("720p") != std::string::npos ||
                nameLines[0].find("4k") != std::string::npos ||
                nameLines[0].find("4K") != std::string::npos ||
                nameLines[0].find("2160p") != std::string::npos ||
                nameLines[0].find("480p") != std::string::npos) {
                qualityStr = nameLines[0];
                addonFromField.clear();
            }
        }
    }

    // 2. Parse s.title
    std::vector<std::string> titleLines;
    {
        std::stringstream ss(s.title);
        std::string line;
        while (std::getline(ss, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            while (!line.empty() && line.front() == ' ') line.erase(line.begin());
            if (!line.empty()) titleLines.push_back(line);
        }
    }

    for (const auto& line : titleLines) {
        size_t seedPos = line.find("\xf0\x9f\x91\xa4");
        if (seedPos != std::string::npos) {
            std::string sub = line.substr(seedPos + 4);
            size_t i = 0;
            while (i < sub.size() && (sub[i] == ' ' || sub[i] == ':')) i++;
            std::string num;
            while (i < sub.size() && isdigit((unsigned char)sub[i])) {
                num += sub[i++];
            }
            if (!num.empty()) seedersStr = num + " Seeds";
        } else {
            std::regex seedRegex(R"((?:seeds?|seeders?|S:)\s*[:]?\s*(\d+))", std::regex::icase);
            std::smatch m;
            if (std::regex_search(line, m, seedRegex)) {
                seedersStr = m[1].str() + " Seeds";
            }
        }

        size_t sizePos = line.find("\xf0\x9f\x92\xbe");
        if (sizePos != std::string::npos) {
            std::string sub = line.substr(sizePos + 4);
            size_t i = 0;
            while (i < sub.size() && sub[i] == ' ') i++;
            std::string sz;
            while (i < sub.size() && (isdigit((unsigned char)sub[i]) || sub[i] == '.' || sub[i] == ' ' || isalpha((unsigned char)sub[i]))) {
                sz += sub[i++];
                if (sz.find("GB") != std::string::npos || sz.find("MB") != std::string::npos ||
                    sz.find("gb") != std::string::npos || sz.find("mb") != std::string::npos) {
                    break;
                }
            }
            while (!sz.empty() && sz.back() == ' ') sz.pop_back();
            if (!sz.empty()) sizeStr = sz;
        } else {
            std::regex sizeRegex(R"((\d+(?:\.\d+)?\s*(?:GB|MB|GiB|MiB)))", std::regex::icase);
            std::smatch m;
            if (std::regex_search(line, m, sizeRegex)) {
                sizeStr = m[1].str();
            }
        }

        size_t provPos = line.find("\xe2\x9a\x99");
        if (provPos != std::string::npos) {
            std::string sub = line.substr(provPos + 3);
            if (sub.size() >= 3 && (unsigned char)sub[0] == 0xef && (unsigned char)sub[1] == 0xb8 && (unsigned char)sub[2] == 0x8f) {
                sub = sub.substr(3);
            }
            size_t i = 0;
            while (i < sub.size() && sub[i] == ' ') i++;
            std::string prov = sub.substr(i);
            while (!prov.empty() && (prov.back() == ' ' || prov.back() == '\r')) prov.pop_back();
            if (!prov.empty()) providerStr = prov;
        }

        bool hasMeta = (seedPos != std::string::npos || sizePos != std::string::npos || provPos != std::string::npos);
        bool isFlagLine = (line.find("/") != std::string::npos && (line.find("\xf0\x9f") != std::string::npos || line.size() < 25));
        if (!hasMeta && !isFlagLine && cleanNameStr.empty()) {
            cleanNameStr = line;
        }
    }

    if (providerStr.empty()) {
        providerStr = addonFromField;
    }
    if (providerStr.empty()) {
        if (!s.infoHash.empty() || s.url.rfind("magnet:", 0) == 0) {
            providerStr = "Torrent";
        } else {
            providerStr = "Stream";
        }
    }

    if (qualityStr.empty()) {
        std::vector<std::string> qCandidates = {"4K", "2160p", "1080p", "720p", "480p"};
        for (const auto& q : qCandidates) {
            if (cleanNameStr.find(q) != std::string::npos || s.title.find(q) != std::string::npos) {
                qualityStr = q;
                break;
            }
        }
    }

    if (s.url.find(".m3u8") != std::string::npos && qualityStr.find("HLS") == std::string::npos) {
        if (!qualityStr.empty()) qualityStr += " HLS";
        else qualityStr = "HLS";
    }

    std::string line1 = providerStr;
    if (!qualityStr.empty()) {
        line1 += " • " + qualityStr;
    }

    std::string line2;
    std::string metaPart;
    if (!seedersStr.empty()) {
        metaPart += seedersStr;
    }
    if (!sizeStr.empty()) {
        if (!metaPart.empty()) metaPart += " • ";
        metaPart += sizeStr;
    }

    if (!metaPart.empty()) {
        line2 = "(" + metaPart + ")";
    } else if (!cleanNameStr.empty()) {
        line2 = "(" + cleanNameStr + ")";
    } else {
        if (!s.infoHash.empty() || s.url.rfind("magnet:", 0) == 0) {
            line2 = "(Torrent Stream)";
        } else {
            line2 = "(Direct Stream)";
        }
    }

    if (line1.size() > 32) line1 = line1.substr(0, 30) + "...";
    if (line2.size() > 36) line2 = line2.substr(0, 34) + "...";

    return {line1, line2};
}

static std::string formatStreamDisplay(const Stream& s) {
    std::string sizeStr;
    std::string seedersStr;
    std::string providerStr;
    std::string qualityStr;
    std::string cleanNameStr;

    // 1. Parse s.name (often "AddonName\nQuality" or "Quality")
    std::vector<std::string> nameLines;
    {
        std::stringstream ss(s.name);
        std::string line;
        while (std::getline(ss, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            while (!line.empty() && line.front() == ' ') line.erase(line.begin());
            if (!line.empty()) nameLines.push_back(line);
        }
    }

    std::string addonFromField;
    if (!nameLines.empty()) {
        addonFromField = nameLines[0];
        if (addonFromField.size() >= 2 && addonFromField.front() == '[' && addonFromField.back() == ']') {
            addonFromField = addonFromField.substr(1, addonFromField.size() - 2);
        }
        if (nameLines.size() > 1) {
            std::string sub = nameLines[1];
            std::string lowAddon = addonFromField;
            for (char& c : lowAddon) c = (char)tolower((unsigned char)c);
            if (lowAddon.find("yastream") != std::string::npos) {
                if (sub == "kisskh") providerStr = "KissKH";
                else if (sub == "onetouchtv") providerStr = "OneTouchTV";
                else if (sub == "kkphim") providerStr = "KKPhim";
                else if (sub == "ophim") providerStr = "OPhim";
                else if (sub == "idrama") providerStr = "iDrama";
                else if (sub == "mkvdrama") providerStr = "MKVDrama";
                else providerStr = sub;
                qualityStr.clear();
            } else {
                qualityStr = sub;
            }
        } else {
            if (nameLines[0].find("1080p") != std::string::npos ||
                nameLines[0].find("720p") != std::string::npos ||
                nameLines[0].find("4k") != std::string::npos ||
                nameLines[0].find("4K") != std::string::npos ||
                nameLines[0].find("2160p") != std::string::npos ||
                nameLines[0].find("480p") != std::string::npos) {
                qualityStr = nameLines[0];
                addonFromField.clear();
            }
        }
    }

    // 2. Parse s.title
    std::vector<std::string> titleLines;
    {
        std::stringstream ss(s.title);
        std::string line;
        while (std::getline(ss, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            while (!line.empty() && line.front() == ' ') line.erase(line.begin());
            if (!line.empty()) titleLines.push_back(line);
        }
    }

    for (const auto& line : titleLines) {
        // Check for seeders (👤 icon: \xF0\x9F\x91\xA4 or text)
        size_t seedPos = line.find("\xf0\x9f\x91\xa4");
        if (seedPos != std::string::npos) {
            std::string sub = line.substr(seedPos + 4);
            size_t i = 0;
            while (i < sub.size() && (sub[i] == ' ' || sub[i] == ':')) i++;
            std::string num;
            while (i < sub.size() && isdigit((unsigned char)sub[i])) {
                num += sub[i++];
            }
            if (!num.empty()) seedersStr = num + " seeds";
        } else {
            std::regex seedRegex(R"((?:seeds?|seeders?|S:)\s*[:]?\s*(\d+))", std::regex::icase);
            std::smatch m;
            if (std::regex_search(line, m, seedRegex)) {
                seedersStr = m[1].str() + " seeds";
            }
        }

        // Check for size (💾 icon: \xF0\x9F\x92\xBE or text)
        size_t sizePos = line.find("\xf0\x9f\x92\xbe");
        if (sizePos != std::string::npos) {
            std::string sub = line.substr(sizePos + 4);
            size_t i = 0;
            while (i < sub.size() && sub[i] == ' ') i++;
            std::string sz;
            while (i < sub.size() && (isdigit((unsigned char)sub[i]) || sub[i] == '.' || sub[i] == ' ' || isalpha((unsigned char)sub[i]))) {
                sz += sub[i++];
                if (sz.find("GB") != std::string::npos || sz.find("MB") != std::string::npos ||
                    sz.find("gb") != std::string::npos || sz.find("mb") != std::string::npos) {
                    break;
                }
            }
            while (!sz.empty() && sz.back() == ' ') sz.pop_back();
            if (!sz.empty()) sizeStr = sz;
        } else {
            std::regex sizeRegex(R"((\d+(?:\.\d+)?\s*(?:GB|MB|GiB|MiB)))", std::regex::icase);
            std::smatch m;
            if (std::regex_search(line, m, sizeRegex)) {
                sizeStr = m[1].str();
            }
        }

        // Check for provider (⚙️ icon: \xE2\x9a\x99 or text)
        size_t provPos = line.find("\xe2\x9a\x99");
        if (provPos != std::string::npos) {
            std::string sub = line.substr(provPos + 3);
            if (sub.size() >= 3 && (unsigned char)sub[0] == 0xef && (unsigned char)sub[1] == 0xb8 && (unsigned char)sub[2] == 0x8f) {
                sub = sub.substr(3);
            }
            size_t i = 0;
            while (i < sub.size() && sub[i] == ' ') i++;
            std::string prov = sub.substr(i);
            while (!prov.empty() && (prov.back() == ' ' || prov.back() == '\r')) prov.pop_back();
            if (!prov.empty()) providerStr = prov;
        }

        bool hasMeta = (seedPos != std::string::npos || sizePos != std::string::npos || provPos != std::string::npos);
        bool isFlagLine = (line.find("/") != std::string::npos && (line.find("\xf0\x9f") != std::string::npos || line.size() < 25));
        if (!hasMeta && !isFlagLine && cleanNameStr.empty()) {
            cleanNameStr = line;
        }
    }

    if (providerStr.empty()) {
        providerStr = addonFromField;
    }

    if (cleanNameStr.empty()) {
        if (!titleLines.empty() && titleLines[0].find("\xf0\x9f\x91\xa4") == std::string::npos) {
            cleanNameStr = titleLines[0];
        } else {
            cleanNameStr = s.title;
        }
    }

    std::string nameFlat;
    for (char c : cleanNameStr) {
        if (c == '\n' || c == '\r') nameFlat += ' ';
        else nameFlat += c;
    }
    while (!nameFlat.empty() && nameFlat.back() == ' ') nameFlat.pop_back();

    std::string res;
    if (!sizeStr.empty()) {
        res += "[" + sizeStr + "] ";
    }
    if (!seedersStr.empty()) {
        res += "[" + seedersStr + "] ";
    }
    if (!providerStr.empty()) {
        res += "[" + providerStr + "] ";
    }

    std::string trailingName;
    if (!qualityStr.empty()) {
        trailingName += qualityStr;
    }
    if (!nameFlat.empty()) {
        if (!trailingName.empty()) trailingName += " — ";
        trailingName += nameFlat;
    }

    if (trailingName.empty()) {
        trailingName = "Stream";
    }

    res += trailingName;
    return res;
}

void App::renderPlayer() {
    double pos = m_player.getPosition();
    bool isNativeTorrent = TorrentStream::instance().isActive() || TorrentStream::instance().isOpening() || !m_lastPlayingMagnet.empty();
    bool hasErr = m_torrentFailed || m_player.hasError();
    if (isNativeTorrent && !TorrentStream::instance().isOpening() && !TorrentStream::instance().isActive() && !m_torrentBuffering && !m_pendingTorrentPlay) {
        hasErr = true;
    }

    std::string errMsg;
    if (m_torrentFailed) {
        errMsg = m_torrentErrorMsg.empty() ? "No seeders or peers available online" : m_torrentErrorMsg;
    } else if (m_player.hasError()) {
        errMsg = m_player.getErrorMessage().empty() ? "Playback decoding failed" : m_player.getErrorMessage();
    } else if (isNativeTorrent && !TorrentStream::instance().isOpening() && !TorrentStream::instance().isActive()) {
        errMsg = "Failed to establish torrent connection (0 peers)";
    }

    // Check if torrent prebuffering is complete
    if (isNativeTorrent && m_torrentBuffering && !hasErr) {
        double cacheSecs = m_player.getCacheDuration();
        bool cacheIdle = m_player.isCacheIdle();
        // Buffer at least 2.0 seconds before starting playback (responsive, smooth streaming)
        if (cacheSecs >= 2.0 || (cacheIdle && cacheSecs > 0.5)) {
            printf("[App] Torrent pre-buffering complete (%.1f s in cache), starting playback!\n", cacheSecs);
            m_player.resume();
            m_torrentBuffering = false;
        }
    }

    bool showLoading = hasErr || (isNativeTorrent ? m_torrentBuffering : (pos <= 0.01));

    if (showLoading) {
        // Keep the render context active to prevent libmpv warning/hang
        m_player.render(SCREEN_W, SCREEN_H);
        SDL_RenderFlush(m_renderer);

        SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 255);
        SDL_RenderClear(m_renderer);

        // Center card coordinates
        int cardX = SCREEN_W/2 - 320;
        int cardY = SCREEN_H/2 - 170;
        int cardW = 640;
        int cardH = 340;

        if (hasErr) {
            // High-visibility glassmorphic error card
            drawFilledRoundRect(cardX, cardY, cardW, cardH, 14, {25, 14, 18, 250});
            drawRoundRect(cardX, cardY, cardW, cardH, 14, {255, 75, 75, 140});

            drawTextCentered("!  UNABLE TO PLAY STREAM", SCREEN_W/2, cardY + 45, {255, 90, 90, 255}, m_fontLarge);
            drawTextCentered(errMsg, SCREEN_W/2, cardY + 105, TEXT_PRIMARY, m_fontNormal);
            drawTextCentered(isNativeTorrent ? "The torrent may have no active seeders, or no playable video." : "The link may have expired, or its server may be down.", SCREEN_W/2, cardY + 145, {180, 195, 215, 255}, m_fontSmall);
            drawTextCentered("Please select a different stream provider or quality option.", SCREEN_W/2, cardY + 175, TEXT_SECONDARY, m_fontSmall);

            int btnW = 300;
            int btnH = 42;
            int btnX = SCREEN_W/2 - btnW/2;
            int btnY = cardY + cardH - 65;

            drawFilledRoundRect(btnX, btnY, btnW, btnH, 8, {220, 53, 69, 220});
            drawRoundRect(btnX, btnY, btnW, btnH, 8, {255, 255, 255, 80});
            drawTextCentered("Press [B] or [A] to Return", SCREEN_W/2, btnY + 10, {255, 255, 255, 255}, m_fontNormal);

            SDL_RenderPresent(m_renderer);
            return;
        }

        // Glassmorphic card body
        drawFilledRoundRect(cardX, cardY, cardW, cardH, 14, {14, 14, 18, 245});
        drawRoundRect(cardX, cardY, cardW, cardH, 14, {255, 255, 255, 35});

        if (isNativeTorrent) {
            auto stats = TorrentStream::instance().getStats();
            drawSpinner(SCREEN_W/2, cardY + 45, 22);

            std::string headerTitle = stats.name.empty() ? "Streaming BitTorrent" : stats.name;
            if (headerTitle.size() > 42) headerTitle = headerTitle.substr(0, 39) + "...";
            drawTextCentered(headerTitle, SCREEN_W/2, cardY + 80, TEXT_PRIMARY, m_fontLarge);

            // Progress bar
            int barW = cardW - 80;
            int barH = 10;
            int barX = cardX + 40;
            int barY = cardY + 120;

            double pct = 0.0;
            std::string statDesc;
            if (TorrentStream::instance().isOpening()) {
                statDesc = stats.statusStr;
            } else if (!m_player.isFileLoaded()) {
                statDesc = "Reading media header & index...";
            } else {
                double cacheSecs = m_player.getCacheDuration();
                pct = (cacheSecs / 2.0) * 100.0;
                if (pct > 100.0) pct = 100.0;
                if (pct < 0.0) pct = 0.0;
                char b[128];
                snprintf(b, sizeof(b), "Buffering: %.1f s / 2.0 s (%.0f%%)", cacheSecs, pct);
                statDesc = b;
            }

            drawTextCentered(statDesc, SCREEN_W/2, cardY + 145, {220, 220, 230, 255}, m_fontNormal);

            // Draw progress bar track & fill
            drawFilledRoundRect(barX, barY, barW, barH, 5, {255, 255, 255, 30});
            if (pct > 0.0) {
                int fillW = (int)((barW * pct) / 100.0);
                if (fillW < 8) fillW = 8;
                drawFilledRoundRect(barX, barY, fillW, barH, 5, ACCENT);
            }

            // Peer info & download speed
            char peerBuf[128];
            snprintf(peerBuf, sizeof(peerBuf), "Peers: %d (peak: %d)  |  Speed: %.2f MB/s",
                     stats.livePeers, stats.peakPeers, stats.speedMBps);
            drawTextCentered(peerBuf, SCREEN_W/2, cardY + 180, TEXT_SECONDARY, m_fontSmall);

            if (stats.piecesTotal > 0) {
                char pieceBuf[128];
                snprintf(pieceBuf, sizeof(pieceBuf), "Pieces: %lld / %lld  |  Total: %.1f MB",
                         (long long)stats.piecesDone, (long long)stats.piecesTotal,
                         stats.totalBytes / (1024.0 * 1024.0));
                drawTextCentered(pieceBuf, SCREEN_W/2, cardY + 210, {160, 175, 195, 255}, m_fontSmall);
            }
        } else {
            drawSpinner(SCREEN_W/2, cardY + 80, 28);
            drawTextCentered("Loading video stream...", SCREEN_W/2, cardY + 140, TEXT_PRIMARY, m_fontLarge);
        }

        // Action button pill: [B] Cancel / Back
        int btnW = 240;
        int btnH = 36;
        int btnX = SCREEN_W/2 - btnW/2;
        int btnY = cardY + cardH - 55;

        drawFilledRoundRect(btnX, btnY, btnW, btnH, 8, {255, 255, 255, 20});
        drawRoundRect(btnX, btnY, btnW, btnH, 8, {255, 255, 255, 45});
        drawTextCentered("[B] Cancel / Back", SCREEN_W/2, btnY + 8, {255, 120, 120, 255}, m_fontSmall);

        SDL_RenderPresent(m_renderer);
    } else {
        // ─── Modern Glassmorphic Player OSD & Buffering ───
        uint32_t now = SDL_GetTicks();
        bool showOsd = (now - m_osdShowTime < 4000) || m_isScrubbing || m_showSubList || m_showAudioList || m_showQualityList;
        bool buffering = m_player.isBuffering();

        // 1. Render the video frame first
        m_player.render(SCREEN_W, SCREEN_H);
        SDL_RenderFlush(m_renderer);

        // Software brightness dimming (for consistent dimming across docked & handheld)
        if (m_brightness < 0.98f) {
            int dimAlpha = (int)((1.0f - m_brightness) * 190.0f);
            if (dimAlpha > 0) {
                drawFilledRect(0, 0, SCREEN_W, SCREEN_H, {0, 0, 0, (Uint8)dimAlpha});
            }
        }

        // 2. Draw OSD/UI overlays on top of the video frame
        if (showOsd) {
            double duration = m_player.getDuration();
            double progress = 0.0;
            double displayPos = m_isScrubbing ? m_scrubCurrentPos : pos;
            if (duration > 0.0) progress = displayPos / duration;

            // ─── Top Info Bar (glassmorphic) ───
            int topBarH = 50;
            drawFilledRect(0, 0, SCREEN_W, topBarH, {0, 0, 0, 210});
            drawFilledRect(0, topBarH - 1, SCREEN_W, 1, {255, 255, 255, 15});

            std::string title = m_detailMeta.name;
            if (title.size() > 55) title = title.substr(0, 52) + "...";
            drawText(title, 30, 12, TEXT_PRIMARY, m_fontNormal);

            std::string timeStr = formatTime(displayPos) + " / " + formatTime(duration);
            drawText(timeStr, SCREEN_W - 200, 15, {200, 200, 210, 255}, m_fontSmall);

            if (TorrentStream::instance().isActive()) {
                auto tstats = TorrentStream::instance().getStats();
                char pbuf[64];
                snprintf(pbuf, sizeof(pbuf), "%d peers | %.2f MB/s", tstats.livePeers, tstats.speedMBps);
                drawText(pbuf, SCREEN_W - 420, 15, {220, 220, 230, 255}, m_fontSmall);
            }

            // ─── Bottom Control Panel (glassmorphic floating) ───
            int panelW = 1000;
            int panelH = 120;
            int panelX = (SCREEN_W - panelW) / 2;
            int panelY = SCREEN_H - panelH - 30;

            // Frosted glass body
            drawFilledRoundRect(panelX, panelY, panelW, panelH, 14, {0, 0, 0, 220});

            // Glass specular highlights
            drawRoundRect(panelX, panelY, panelW, panelH, 14, {255, 255, 255, 25});

            // ─── Progress Bar ───
            int barX = panelX + 30;
            int barY = panelY + 26;
            int barW = panelW - 60;
            int barH = 6;

            // Track background
            drawFilledRoundRect(barX, barY, barW, barH, 3, {255, 255, 255, 20});

            // Filled progress
            int fillW = (int)(progress * barW);
            if (fillW > 0) {
                drawFilledRoundRect(barX, barY, fillW, barH, 3, {255, 255, 255, 230});

                // Thumb/scrubber
                int thumbX = barX + fillW;
                int thumbSize = 14;
                drawFilledRoundRect(thumbX - thumbSize/2 - 2, barY - thumbSize/2 + 1, thumbSize + 4, thumbSize + 2, 8, {255, 255, 255, 60});
                drawFilledRoundRect(thumbX - thumbSize/2, barY - thumbSize/2 + 2, thumbSize, thumbSize, 7, {255, 255, 255, 255});
            }

            // ─── Control Buttons Row ───
            int ctrlY = panelY + 56;

            int btnBackW = 60;
            int btnSeekLW = 80;
            int btnPlayW = 110;
            int btnSeekRW = 80;
            int btnSubW = 60;
            int btnAudW = 60;
            int btnGap = 20;

            int totalRowW = btnBackW + btnSeekLW + btnPlayW + btnSeekRW + btnSubW + btnAudW + (5 * btnGap);
            int rowStartX = panelX + (panelW - totalRowW) / 2;

            int backX = rowStartX;
            int seekLX = backX + btnBackW + btnGap;
            int pillX = seekLX + btnSeekLW + btnGap;
            int seekRX = pillX + btnPlayW + btnGap;
            int utilX = seekRX + btnSeekRW + btnGap;
            int audX = utilX + btnSubW + btnGap;

            // BACK button
            drawFilledRoundRect(backX, ctrlY, btnBackW, 30, 8, {255, 80, 80, 20});
            drawRoundRect(backX, ctrlY, btnBackW, 30, 8, {255, 100, 100, 40});
            drawTextCentered("BACK", backX + btnBackW / 2, ctrlY + 5, {255, 130, 130, 255}, m_fontSmall);

            // -10s button
            drawFilledRoundRect(seekLX, ctrlY, btnSeekLW, 30, 8, {255, 255, 255, 15});
            drawRoundRect(seekLX, ctrlY, btnSeekLW, 30, 8, {255, 255, 255, 30});
            drawTextCentered("-10s", seekLX + btnSeekLW / 2, ctrlY + 5, {200, 200, 220, 255}, m_fontSmall);

            // Play/Pause button
            bool paused = m_player.isPaused();
            if (!paused) {
                drawFilledRoundRect(pillX - 2, ctrlY - 2, btnPlayW + 4, 34, 8, {255, 255, 255, 30});
            }
            drawFilledRoundRect(pillX, ctrlY, btnPlayW, 30, 8, paused ? SDL_Color{255, 100, 100, 60} : SDL_Color{255, 255, 255, 40});
            drawRoundRect(pillX, ctrlY, btnPlayW, 30, 8, {255, 255, 255, 60});
            drawTextCentered(paused ? "PLAY" : "PAUSE", pillX + btnPlayW / 2, ctrlY + 5, paused ? SDL_Color{255, 140, 140, 255} : SDL_Color{255, 255, 255, 255}, m_fontSmall);

            // +10s button
            drawFilledRoundRect(seekRX, ctrlY, btnSeekRW, 30, 8, {255, 255, 255, 15});
            drawRoundRect(seekRX, ctrlY, btnSeekRW, 30, 8, {255, 255, 255, 30});
            drawTextCentered("+10s", seekRX + btnSeekRW / 2, ctrlY + 5, {200, 200, 220, 255}, m_fontSmall);

            // SUB button
            drawFilledRoundRect(utilX, ctrlY, btnSubW, 30, 8, {255, 255, 255, 15});
            drawRoundRect(utilX, ctrlY, btnSubW, 30, 8, {255, 255, 255, 30});
            drawTextCentered("SUB", utilX + btnSubW / 2, ctrlY + 5, {180, 180, 200, 255}, m_fontSmall);

            // AUD button
            drawFilledRoundRect(audX, ctrlY, btnAudW, 30, 8, {255, 255, 255, 15});
            drawRoundRect(audX, ctrlY, btnAudW, 30, 8, {255, 255, 255, 30});
            drawTextCentered("AUD", audX + btnAudW / 2, ctrlY + 5, {180, 180, 200, 255}, m_fontSmall);

            // Controller hints (centered with extra padding)
            drawTextCentered("[A] Play/Pause   [L/R] -/+5s Seek   [Hold R] 2X Speed   [Y] Subs   [X] Audio   [B] Back",
                             SCREEN_W / 2, panelY + panelH - 26, {120, 120, 140, 180}, m_fontSmall);
        }

        // 3. Swipe to Scrub Indicator
        if (m_isScrubbing) {
            int scrubW = 340;
            int scrubH = 64;
            int scrubX = SCREEN_W/2 - scrubW/2;
            int scrubY = 80;
            drawFilledRoundRect(scrubX, scrubY, scrubW, scrubH, 12, {14, 14, 16, 240});
            drawRoundRect(scrubX, scrubY, scrubW, scrubH, 12, ACCENT);
            double scrubDelta = m_scrubCurrentPos - m_scrubStartPos;
            int deltaSec = (int)std::round(scrubDelta);
            std::string deltaStr = (deltaSec >= 0 ? "+" : "") + std::to_string(deltaSec) + "s";
            std::string scrubStr = "Scrub: " + formatTime(m_scrubCurrentPos) + "  (" + deltaStr + ")";
            drawTextCentered(scrubStr, scrubX + scrubW / 2, scrubY + 20, TEXT_PRIMARY, m_fontNormal);
        }

        // 4. Subtitle / Audio Track List overlays
        if (m_showSubList) {
            int subW = 560;
            int subH = 430;
            int subX = SCREEN_W/2 - subW/2;
            int subY = SCREEN_H/2 - subH/2;

            drawFilledRoundRect(subX, subY, subW, subH, 16, {16, 16, 18, 250});
            drawRoundRect(subX, subY, subW, subH, 16, {50, 50, 56, 200});

            if (m_subAddonMode) {
                // ─── Addon Subtitles View (OpenSubtitles v3) ───
                drawText("Addon Subtitles (OpenSubtitles v3)", subX + 28, subY + 20, ACCENT, m_fontLarge);

                if (m_subAddonLoading.load()) {
                    drawSpinner(subX + subW / 2, subY + subH / 2 - 20, 22);
                    drawTextCentered("Searching OpenSubtitles v3...", subX + subW / 2, subY + subH / 2 + 18, TEXT_PRIMARY, m_fontNormal);
                    drawTextCentered("[B] Cancel & Resume Video", subX + subW / 2, subY + subH - 35, TEXT_SECONDARY, m_fontSmall);
                } else {
                    std::vector<Subtitle> localSubs;
                    {
                        std::lock_guard<std::mutex> lock(m_subMutex);
                        localSubs = m_addonSubtitles;
                    }

                    if (localSubs.empty()) {
                        drawTextCentered("No external subtitles found for this title.", subX + subW / 2, subY + subH / 2 - 10, TEXT_SECONDARY, m_fontNormal);
                        drawTextCentered("[B] Back & Resume Video", subX + subW / 2, subY + subH - 35, TEXT_PRIMARY, m_fontSmall);
                    } else {
                        std::string countStr = std::to_string(localSubs.size()) + " subtitles found:";
                        drawText(countStr, subX + 28, subY + 56, TEXT_SECONDARY, m_fontSmall);

                        int maxVis = 6;
                        int startIdx = 0;
                        if (m_subAddonIndex >= maxVis) startIdx = m_subAddonIndex - maxVis + 1;

                        int rowY = subY + 80;
                        for (int i = startIdx; i < (int)localSubs.size() && i < startIdx + maxVis; i++) {
                            bool sel = (i == m_subAddonIndex);
                            SDL_Color bg = sel ? CARD_HL : SDL_Color{24, 24, 28, 200};
                            drawFilledRoundRect(subX + 24, rowY, subW - 48, 44, 8, bg);
                            if (sel) {
                                drawRoundRect(subX + 24, rowY, subW - 48, 44, 8, ACCENT);
                            }

                            // Language badge pill
                            std::string lang = localSubs[i].lang;
                            for (char& c : lang) c = (char)toupper((unsigned char)c);
                            if (lang.empty()) lang = "SUB";
                            drawFilledRoundRect(subX + 36, rowY + 10, 48, 24, 4, {255, 255, 255, 30});
                            drawTextCentered(lang, subX + 60, rowY + 14, ACCENT, m_fontSmall);

                            // Subtitle title / file
                            std::string subName = localSubs[i].title;
                            if (subName.empty()) subName = localSubs[i].lang + " Subtitle #" + std::to_string(i + 1);
                            if (subName.size() > 48) subName = subName.substr(0, 45) + "..";
                            drawText(subName, subX + 96, rowY + 13, sel ? ACCENT : TEXT_PRIMARY, m_fontSmall);

                            rowY += 50;
                        }

                        // Bottom action legend
                        drawTextCentered("[A] Download & Apply   [B] Cancel & Resume", subX + subW / 2, subY + subH - 30, TEXT_SECONDARY, m_fontSmall);
                    }
                }
            } else {
                // ─── Standard Subtitles View (Add button + Embedded tracks) ───
                drawText("Subtitles", subX + 28, subY + 18, TEXT_PRIMARY, m_fontLarge);

                // Option 0: Add subtitle from addon button
                int btnAddY = subY + 58;
                bool selAdd = (m_subListIndex == 0);
                drawFilledRoundRect(subX + 24, btnAddY, subW - 48, 44, 8, selAdd ? CARD_HL : SDL_Color{26, 26, 30, 230});
                if (selAdd) {
                    drawRoundRect(subX + 24, btnAddY, subW - 48, 44, 8, ACCENT);
                } else {
                    drawRoundRect(subX + 24, btnAddY, subW - 48, 44, 8, {50, 50, 58, 180});
                }
                drawText("+ Add Subtitle from Addon (OpenSubtitles v3)", subX + 42, btnAddY + 12, selAdd ? ACCENT : TEXT_PRIMARY, m_fontNormal);

                // Divider label
                drawText("Embedded Tracks:", subX + 28, subY + 114, TEXT_SECONDARY, m_fontSmall);

                auto tracks = m_player.getSubtitleTracks();
                int maxVis = 5;
                int startIdx = 0;
                if (m_subListIndex > 0) {
                    int trackSelected = m_subListIndex - 1;
                    if (trackSelected >= maxVis) startIdx = trackSelected - maxVis + 1;
                }

                int rowY = subY + 138;
                for (int i = startIdx; i < (int)tracks.size() && i < startIdx + maxVis; i++) {
                    bool sel = (m_subListIndex == 1 + i);
                    SDL_Color bg = sel ? CARD_HL : (tracks[i].selected ? SDL_Color{255, 255, 255, 35} : SDL_Color{24, 24, 28, 200});
                    drawFilledRoundRect(subX + 24, rowY, subW - 48, 42, 6, bg);
                    if (sel) {
                        drawRoundRect(subX + 24, rowY, subW - 48, 42, 6, ACCENT);
                    }

                    std::string name = tracks[i].name;
                    if (tracks[i].selected) name = "[Active] " + name;
                    drawText(name, subX + 38, rowY + 11, sel ? ACCENT : TEXT_PRIMARY, m_fontNormal);
                    rowY += 48;
                }

                // Bottom action legend
                drawTextCentered("[A] Select   [B] Close", subX + subW / 2, subY + subH - 28, TEXT_SECONDARY, m_fontSmall);
            }
        }

        if (m_showQualityList) {
            int qualW = 640;
            int qualH = 420;
            int qualX = SCREEN_W/2 - qualW/2;
            int qualY = SCREEN_H/2 - qualH/2;

            drawFilledRoundRect(qualX, qualY, qualW, qualH, 14, {0, 0, 0, 240});
            drawRoundRect(qualX, qualY, qualW, qualH, 14, {120, 220, 120, 60});

            drawText("Select Quality / Stream", qualX + 25, qualY + 20, {120, 220, 120, 255}, m_fontNormal);

            std::vector<Stream> localStreams;
            {
                std::lock_guard<std::mutex> lock(m_streamsMutex);
                localStreams = m_detailStreams;
            }

            int maxVis = 7;
            int startIdx = 0;
            if (m_qualityListIndex >= maxVis) startIdx = m_qualityListIndex - maxVis + 1;

            int rowY = qualY + 65;
            for (int i = startIdx; i < (int)localStreams.size() && i < startIdx + maxVis; i++) {
                bool sel = (i == m_qualityListIndex);
                SDL_Color bg = sel ? CARD_HL : SDL_Color{255, 255, 255, 10};
                drawFilledRoundRect(qualX + 20, rowY, qualW - 40, 42, 6, bg);
                if (sel) drawRoundRect(qualX + 20, rowY, qualW - 40, 42, 6, {120, 220, 120, 200});

                std::string label = formatStreamDisplay(localStreams[i]);
                if (label.size() > 72) label = label.substr(0, 69) + "...";

                drawText(label, qualX + 35, rowY + 9, sel ? SDL_Color{120, 220, 120, 255} : TEXT_PRIMARY, m_fontSmall);
                rowY += 48;
            }

            if (localStreams.empty()) {
                drawTextCentered("No alternate streams available", SCREEN_W/2, qualY + qualH/2, TEXT_SECONDARY, m_fontNormal);
            }
        }

        if (m_showAudioList) {
            int audW = 480;
            int audH = 400;
            int audX = SCREEN_W/2 - audW/2;
            int audY = SCREEN_H/2 - audH/2;

            drawFilledRoundRect(audX, audY, audW, audH, 14, {0, 0, 0, 240});
            drawRoundRect(audX, audY, audW, audH, 14, {255, 255, 255, 40});

            drawText("Select Audio Track", audX + 25, audY + 20, ACCENT, m_fontNormal);

            auto tracks = m_player.getAudioTracks();
            int maxVis = 6;
            int startIdx = 0;
            if (m_audioListIndex >= maxVis) startIdx = m_audioListIndex - maxVis + 1;
            
            int rowY = audY + 65;
            for (int i = startIdx; i < (int)tracks.size() && i < startIdx + maxVis; i++) {
                bool sel = (i == m_audioListIndex);
                SDL_Color bg = sel ? CARD_HL : (tracks[i].selected ? SDL_Color{255, 255, 255, 35} : SDL_Color{255, 255, 255, 10});
                drawFilledRoundRect(audX + 20, rowY, audW - 40, 42, 6, bg);
                if (sel) {
                    drawRoundRect(audX + 20, rowY, audW - 40, 42, 6, ACCENT);
                }
                
                std::string name = tracks[i].name;
                if (tracks[i].selected) name = "[Active] " + name;
                drawText(name, audX + 35, rowY + 9, sel ? ACCENT : TEXT_PRIMARY, m_fontNormal);
                rowY += 48;
            }
        }

        if (buffering) {
            // Draw a nice centered glassmorphic buffering spinner card
            int cardW = 260;
            int cardH = 90;
            int cardX = (SCREEN_W - cardW) / 2;
            int cardY = (SCREEN_H - cardH) / 2;

            drawFilledRoundRect(cardX, cardY, cardW, cardH, 10, {0, 0, 0, 220});
            drawRoundRect(cardX, cardY, cardW, cardH, 10, {255, 255, 255, 40});
            drawSpinner(SCREEN_W / 2, cardY + 30, 14);

            double pct = m_player.getBufferingPercentage();
            std::string bufText = "Buffering... " + std::to_string((int)pct) + "%";
            drawText(bufText, SCREEN_W / 2 - 65, cardY + 55, TEXT_PRIMARY, m_fontSmall);
        }

        // 5. 2X Speed Indicator (top-right badge shown while fast-forwarding at 2X)
        if (m_is2xSpeed) {
            int badgeW = 110;
            int badgeH = 36;
            int badgeX = SCREEN_W - badgeW - 25;
            int badgeY = 20;

            drawFilledRoundRect(badgeX, badgeY, badgeW, badgeH, 8, {15, 20, 30, 220});
            drawRoundRect(badgeX, badgeY, badgeW, badgeH, 8, ACCENT);
            drawTextCentered("2X  ▶▶", badgeX + badgeW / 2, badgeY + 6, ACCENT, m_fontNormal);
        }

        // 6. Skip Indicator Badge (+5s, +10s, -15s, etc.)
        if (!m_isScrubbing && (now - m_skipShowTime < 1300)) {
            int pillW = 220;
            int pillH = 68;
            int pillX = (SCREEN_W - pillW) / 2;
            int pillY = SCREEN_H / 2 - 80;

            int totalSec = (int)std::round(m_skipDelta);
            bool isPos = totalSec >= 0;
            int absSec = std::abs(totalSec);
            std::string deltaText;
            if (absSec >= 60) {
                int m = absSec / 60;
                int s = absSec % 60;
                deltaText = (isPos ? "+" : "-") + std::to_string(m) + "m" + (s > 0 ? (" " + std::to_string(s) + "s") : "");
            } else {
                deltaText = (isPos ? "+" : "-") + std::to_string(absSec) + "s";
            }
            std::string iconText = isPos ? "▶▶  " : "◀◀  ";

            drawFilledRoundRect(pillX, pillY, pillW, pillH, 14, {14, 14, 16, 240});
            drawRoundRect(pillX, pillY, pillW, pillH, 14, isPos ? SDL_Color{255, 255, 255, 200} : SDL_Color{255, 110, 110, 180});

            drawTextCentered(iconText + deltaText, pillX + pillW / 2, pillY + 12, isPos ? SDL_Color{255, 255, 255, 255} : SDL_Color{255, 125, 125, 255}, m_fontLarge);
            std::string posStr = formatTime(m_player.getPosition());
            drawTextCentered(posStr, pillX + pillW / 2, pillY + 44, TEXT_SECONDARY, m_fontSmall);
        }

        // 7. Brightness HUD (Left side swipe indicator)
        if (now - m_brightnessShowTime < 1500) {
            int hudW = 50;
            int hudH = 210;
            int hudX = 40;
            int hudY = (SCREEN_H - hudH) / 2;

            drawFilledRoundRect(hudX, hudY, hudW, hudH, 12, {14, 14, 16, 240});
            drawRoundRect(hudX, hudY, hudW, hudH, 12, {255, 205, 50, 120});

            drawTextCentered("BRT", hudX + hudW / 2, hudY + 10, {255, 215, 60, 255}, m_fontSmall);

            int barW = 8;
            int barH = 120;
            int barX = hudX + (hudW - barW) / 2;
            int barY = hudY + 36;
            drawFilledRoundRect(barX, barY, barW, barH, 4, {255, 255, 255, 30});

            float brtClamped = std::clamp(m_brightness, 0.0f, 1.0f);
            int fillH = (int)(brtClamped * barH);
            if (fillH > 0) {
                int fillY = barY + barH - fillH;
                drawFilledRoundRect(barX, fillY, barW, fillH, 4, {255, 210, 50, 255});
            }

            std::string pctStr = std::to_string((int)std::round(brtClamped * 100.0f)) + "%";
            drawTextCentered(pctStr, hudX + hudW / 2, hudY + hudH - 26, TEXT_PRIMARY, m_fontSmall);
        }

        // 8. Volume HUD (Right side swipe indicator)
        if (now - m_volumeShowTime < 1500) {
            int hudW = 50;
            int hudH = 210;
            int hudX = SCREEN_W - hudW - 40;
            int hudY = (SCREEN_H - hudH) / 2;

            drawFilledRoundRect(hudX, hudY, hudW, hudH, 12, {14, 14, 16, 240});
            drawRoundRect(hudX, hudY, hudW, hudH, 12, {255, 255, 255, 140});

            drawTextCentered("VOL", hudX + hudW / 2, hudY + 10, {255, 255, 255, 255}, m_fontSmall);

            int barW = 8;
            int barH = 120;
            int barX = hudX + (hudW - barW) / 2;
            int barY = hudY + 36;
            drawFilledRoundRect(barX, barY, barW, barH, 4, {255, 255, 255, 30});

            double curVol = m_player.getVolume();
            int fillH = (int)((std::clamp(curVol, 0.0, 100.0) / 100.0) * barH);
            if (fillH > 0) {
                int fillY = barY + barH - fillH;
                drawFilledRoundRect(barX, fillY, barW, fillH, 4, {255, 255, 255, 255});
            }

            std::string pctStr = std::to_string((int)std::round(curVol)) + "%";
            drawTextCentered(pctStr, hudX + hudW / 2, hudY + hudH - 26, TEXT_PRIMARY, m_fontSmall);
        }

        renderResourceHUD();
        SDL_RenderPresent(m_renderer);
    }
}

void App::streamLines(const Stream& s, std::string& line1, std::string& line2) {
    StreamCardDisplay card = formatStreamCard(s);
    line1 = card.line1;
    line2 = card.line2;
}

void App::updateCacheSizes() {
    uint64_t imgBytes = 0;
    uint64_t logBytes = 0;
    uint64_t homeBytes = 0;
    uint64_t histBytes = 0;

    DIR* dir = opendir(CACHE_DIR);
    if (dir) {
        struct dirent* ent;
        while ((ent = readdir(dir)) != nullptr) {
            std::string name = ent->d_name;
            if (name == "." || name == "..") continue;
            std::string fullPath = std::string(CACHE_DIR) + "/" + name;
            struct stat st;
            if (stat(fullPath.c_str(), &st) == 0) {
                imgBytes += st.st_size;
            }
        }
        closedir(dir);
    }

    struct stat st;
    if (stat(LOG_FILE, &st) == 0) logBytes = st.st_size;
    if (stat(HOME_CACHE, &st) == 0) homeBytes = st.st_size;
    if (stat(LIB_FILE, &st) == 0) histBytes = st.st_size;

    m_cachedImgBytes = imgBytes;
    m_cachedLogBytes = logBytes;
    m_cachedHomeBytes = homeBytes;
    m_cachedHistoryBytes = histBytes;
    m_totalCacheBytes = imgBytes + logBytes + homeBytes + histBytes;

    m_lastCacheCalcTime = SDL_GetTicks();
}

void App::renderResourceHUD() {
    if (!m_addonManager.getShowResourceMonitor()) return;

    // In player screen, only render HUD when OSD or scrub is visible
    if (m_screen == Screen::PLAYER && m_osdShowTime == 0 && !m_isScrubbing) {
        return;
    }

    auto formatBytes = [](uint64_t bytes) -> std::string {
        char buf[64];
        if (bytes >= 1024 * 1024) {
            snprintf(buf, sizeof(buf), "%.1f MB", (double)bytes / (1024.0 * 1024.0));
        } else if (bytes >= 1024) {
            snprintf(buf, sizeof(buf), "%.1f KB", (double)bytes / 1024.0);
        } else {
            snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)bytes);
        }
        return std::string(buf);
    };

    std::vector<std::string> parts;

    // 1. RAM Usage
    if (m_addonManager.getShowRamUsage()) {
        uint64_t usedRamMb = 0;
#ifdef __SWITCH__
        struct mallinfo mi = mallinfo();
        size_t usedBytes = (size_t)mi.uordblks + (size_t)mi.hblkhd;
        usedRamMb = (uint64_t)(usedBytes / (1024 * 1024));
        if (usedRamMb == 0 && usedBytes > 0) usedRamMb = 1;
#else
        struct rusage usage;
        if (getrusage(RUSAGE_SELF, &usage) == 0) {
            usedRamMb = usage.ru_maxrss / 1024;
        }
#endif
        if (usedRamMb > 0) {
            parts.push_back("RAM: " + std::to_string(usedRamMb) + " MB");
        }
    }

    // 2. Cache Usage
    if (m_addonManager.getShowCacheUsage()) {
        if (SDL_GetTicks() - m_lastCacheCalcTime > 15000 || m_lastCacheCalcTime == 0) {
            updateCacheSizes();
        }
        parts.push_back("Cache: " + formatBytes(m_totalCacheBytes));
    }

    // 3. CPU Usage
    if (m_addonManager.getShowCpuUsage()) {
        static uint32_t lastTicks = 0;
        static int smoothedCpu = 12;
        uint32_t now = SDL_GetTicks();
        if (lastTicks > 0) {
            uint32_t frameElapsed = now - lastTicks;
            int instant = std::clamp((int)(frameElapsed * 100 / 17), 1, 99);
            smoothedCpu = (smoothedCpu * 7 + instant) / 8;
        }
        lastTicks = now;
        parts.push_back("CPU: " + std::to_string(smoothedCpu) + "%");
    }

    // 4. Data Usage
    if (m_addonManager.getShowDataUsage()) {
        uint64_t netBytes = g_totalNetworkBytes.load(std::memory_order_relaxed);
        parts.push_back("Net: " + formatBytes(netBytes));
    }

    if (parts.empty()) return;

    std::string hudStr;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) hudStr += "  |  ";
        hudStr += parts[i];
    }

    int textW = 0, textH = 0;
    TTF_SizeUTF8(m_fontSmall, hudStr.c_str(), &textW, &textH);
    int hudW = textW + 24;
    int hudH = 24;
    int hudX = SCREEN_W - hudW - 20;
    int hudY = SCREEN_H - 31; // Centered inside the 38px bottom navbar

    drawFilledRoundRect(hudX, hudY, hudW, hudH, 12, {20, 20, 24, 230});
    drawRoundRect(hudX, hudY, hudW, hudH, 12, {50, 50, 60, 160});
    drawTextCentered(hudStr, hudX + hudW / 2, hudY + 3, {230, 230, 235, 255}, m_fontSmall);
}

void App::drawSpinner(int cx, int cy, int radius) {
    // Directly renders the user's 3D glowing pill asset
    // Aspect ratio of the pill asset is 205 x 136 (~1.507 : 1)
    int baseH = std::max(22, (int)(radius * 1.9));
    int baseW = (int)(baseH * (205.0 / 136.0));

    double time = SDL_GetTicks() / 1000.0;
    // Elegant smooth breathing pulse in scale (0.94 - 1.06)
    double pulse = std::sin(time * 3.5);
    double scale = 1.0 + 0.06 * pulse;
    int pillW = (int)(baseW * scale);
    int pillH = (int)(baseH * scale);

    // Centered directly at (cx, cy) with subtle organic vertical hover
    int renderX = cx - pillW / 2;
    int renderY = cy - pillH / 2 + (int)(std::sin(time * 3.0) * 2.0);

    // Subtle breathing in opacity (190 - 255)
    Uint8 alpha = (Uint8)(222 + 33 * pulse);

    if (m_pillTexture) {
        SDL_SetTextureAlphaMod(m_pillTexture, alpha);
        SDL_Rect dst = {renderX, renderY, pillW, pillH};
        SDL_RenderCopy(m_renderer, m_pillTexture, nullptr, &dst);
        SDL_SetTextureAlphaMod(m_pillTexture, 255);
    } else {
        // High-precision vector fallback: pure white pill with soft layered ambient shadow
        int r = pillH / 2;
        drawFilledRoundRect(renderX - 2, renderY + 4, pillW + 4, pillH, r, {0, 0, 0, 70});
        drawFilledRoundRect(renderX, renderY + 2, pillW, pillH, r, {0, 0, 0, 120});
        drawFilledRoundRect(renderX, renderY, pillW, pillH, r, {255, 255, 255, alpha});
        drawRoundRect(renderX, renderY, pillW, pillH, r, {255, 255, 255, 200});
    }
}

static std::string urlToHash(const std::string& key) {
    uint64_t hash = 14695981039346656037ULL;
    for (char c : key) {
        hash ^= (uint64_t)(unsigned char)c;
        hash *= 1099511628211ULL;
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)hash);
    return std::string(buf);
}

std::string App::getDiskCachePath(const std::string& key) {
    if (key.empty()) return "";
    return std::string(CACHE_DIR) + "/" + urlToHash(key) + ".cache";
}

bool App::readDiskCache(const std::string& path, std::string& outData) {
    if (path.empty()) return false;
    FILE* fp = fopen(path.c_str(), "rb");
    if (!fp) {
        if (path.rfind("sdmc:", 0) == 0) {
            std::string alt = path.substr(5);
            fp = fopen(alt.c_str(), "rb");
        } else if (path[0] == '/') {
            std::string alt = "sdmc:" + path;
            fp = fopen(alt.c_str(), "rb");
        }
    }
    if (!fp) return false;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    if (sz <= 0 || sz > 15 * 1024 * 1024) {
        fclose(fp);
        return false;
    }
    fseek(fp, 0, SEEK_SET);
    outData.resize(static_cast<size_t>(sz));
    size_t readBytes = fread(&outData[0], 1, sz, fp);
    fclose(fp);
    return readBytes == static_cast<size_t>(sz);
}

void App::writeDiskCache(const std::string& path, const std::string& data) {
    if (path.empty() || data.empty()) return;
    FILE* fp = fopen(path.c_str(), "wb");
    if (!fp) {
        if (path.rfind("sdmc:", 0) == 0) {
            std::string alt = path.substr(5);
            fp = fopen(alt.c_str(), "wb");
        } else if (path[0] == '/') {
            std::string alt = "sdmc:" + path;
            fp = fopen(alt.c_str(), "wb");
        }
    }
    if (fp) {
        fwrite(data.data(), 1, data.size(), fp);
        fclose(fp);
    }
}

void App::prequeuePosters(const std::vector<CatalogRow>& rows, int maxRows) {
    std::lock_guard<std::mutex> lock(m_downloadQueueMutex);
    for (int r = 0; r < (int)rows.size() && r < maxRows; ++r) {
        for (const auto& item : rows[r].items) {
            if (item.poster.empty()) continue;
            if (m_imageCache && m_imageCache->has(item.poster)) continue;

            bool alreadyQueued = false;
            for (const auto& job : m_downloadQueue) {
                if (job.url == item.poster) {
                    alreadyQueued = true;
                    break;
                }
            }
            if (!alreadyQueued) {
                m_downloadQueue.push_back({item.poster});
            }
        }
    }
    m_downloadQueueCV.notify_all();
}

bool App::saveHomeCache(const std::string& path, const std::vector<CatalogRow>& catalogs) {
    if (catalogs.empty()) return false;
    rapidjson::StringBuffer sb;
    rapidjson::Writer<rapidjson::StringBuffer> writer(sb);

    writer.StartObject();
    writer.Key("catalogs");
    writer.StartArray();
    for (const auto& row : catalogs) {
        writer.StartObject();
        writer.Key("addonName");    writer.String(row.addonName.c_str());
        writer.Key("catalogName");  writer.String(row.catalogName.c_str());
        writer.Key("type");         writer.String(row.type.c_str());
        writer.Key("catalogId");    writer.String(row.catalogId.c_str());
        writer.Key("transportUrl"); writer.String(row.transportUrl.c_str());
        writer.Key("sortOrder");    writer.Int(row.sortOrder);
        writer.Key("items");
        writer.StartArray();
        for (const auto& item : row.items) {
            writer.StartObject();
            writer.Key("id");          writer.String(item.id.c_str());
            writer.Key("type");        writer.String(item.type.c_str());
            writer.Key("name");        writer.String(item.name.c_str());
            writer.Key("poster");      writer.String(item.poster.c_str());
            writer.Key("releaseInfo"); writer.String(item.releaseInfo.c_str());
            writer.Key("imdbRating");  writer.String(item.imdbRating.c_str());
            writer.EndObject();
        }
        writer.EndArray();
        writer.EndObject();
    }
    writer.EndArray();
    writer.EndObject();

    std::ofstream file(path);
    if (!file.is_open()) return false;
    file << sb.GetString();
    return true;
}

bool App::loadHomeCache(const std::string& path, std::vector<CatalogRow>& outCatalogs) {
    std::ifstream file(path);
    if (!file.is_open()) return false;
    std::string content((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());
    if (content.empty()) return false;

    rapidjson::Document doc;
    doc.Parse(content.c_str());
    if (doc.HasParseError() || !doc.IsObject() || !doc.HasMember("catalogs") || !doc["catalogs"].IsArray()) {
        return false;
    }

    outCatalogs.clear();
    for (const auto& r : doc["catalogs"].GetArray()) {
        if (!r.IsObject()) continue;
        CatalogRow row;
        if (r.HasMember("addonName") && r["addonName"].IsString()) row.addonName = r["addonName"].GetString();
        if (r.HasMember("catalogName") && r["catalogName"].IsString()) row.catalogName = r["catalogName"].GetString();
        if (r.HasMember("type") && r["type"].IsString()) row.type = r["type"].GetString();
        if (r.HasMember("catalogId") && r["catalogId"].IsString()) row.catalogId = r["catalogId"].GetString();
        if (r.HasMember("transportUrl") && r["transportUrl"].IsString()) row.transportUrl = r["transportUrl"].GetString();
        if (r.HasMember("sortOrder") && r["sortOrder"].IsInt()) row.sortOrder = r["sortOrder"].GetInt();
        if (r.HasMember("items") && r["items"].IsArray()) {
            for (const auto& m : r["items"].GetArray()) {
                if (!m.IsObject()) continue;
                MetaItem item;
                if (m.HasMember("id") && m["id"].IsString()) item.id = m["id"].GetString();
                if (m.HasMember("type") && m["type"].IsString()) item.type = m["type"].GetString();
                if (m.HasMember("name") && m["name"].IsString()) item.name = m["name"].GetString();
                if (m.HasMember("poster") && m["poster"].IsString()) item.poster = m["poster"].GetString();
                if (m.HasMember("releaseInfo") && m["releaseInfo"].IsString()) item.releaseInfo = m["releaseInfo"].GetString();
                if (m.HasMember("imdbRating") && m["imdbRating"].IsString()) item.imdbRating = m["imdbRating"].GetString();
                if (item.addonName.empty()) item.addonName = row.addonName;
                row.items.push_back(std::move(item));
            }
        }
        if (!row.items.empty()) {
            outCatalogs.push_back(std::move(row));
        }
    }
    return !outCatalogs.empty();
}

void App::downloadWorkerLoop() {
    while (m_downloadWorkerRunning) {
        DownloadJob job;
        {
            std::unique_lock<std::mutex> lock(m_downloadQueueMutex);
            m_downloadQueueCV.wait(lock, [this]() {
                return !m_downloadQueue.empty() || !m_downloadWorkerRunning;
            });
            if (!m_downloadWorkerRunning) break;
            job = m_downloadQueue.front();
            m_downloadQueue.erase(m_downloadQueue.begin());
        }

        std::string urlCacheFile = getDiskCachePath(job.url);

        std::string imgData;
        bool loadedFromDisk = false;

        // 0. Check direct local file path (for local media posters)
        if (!loadedFromDisk && !job.url.empty() && (job.url[0] == '/' || job.url.rfind("sdmc:", 0) == 0)) {
            if (readDiskCache(job.url, imgData)) {
                loadedFromDisk = true;
            }
        }

        // 1. Check disk cache
        if (!loadedFromDisk && !urlCacheFile.empty() && readDiskCache(urlCacheFile, imgData)) {
            loadedFromDisk = true;
        }

        // 3. Online lookup for local videos: local-lookup:type:query
        if (!loadedFromDisk && job.url.rfind("local-lookup:", 0) == 0) {
            std::string rem = job.url.substr(13); // after "local-lookup:"
            size_t colon = rem.find(':');
            std::string qType = "movie";
            std::string qTitle = rem;
            if (colon != std::string::npos) {
                qType = rem.substr(0, colon);
                qTitle = rem.substr(colon + 1);
            }
            if (qType != "series") qType = "movie";

            auto doCinemetaLookup = [&](const std::string& type, const std::string& title) -> std::string {
                std::string encTitle;
                for (char c : title) {
                    if (isalnum((unsigned char)c)) encTitle += c;
                    else if (c == ' ') encTitle += "%20";
                    else {
                        char hbuf[4];
                        snprintf(hbuf, sizeof(hbuf), "%%%02X", (unsigned char)c);
                        encTitle += hbuf;
                    }
                }
                std::string metaUrl = "https://v3-cinemeta.strem.io/catalog/" + type + "/top/search=" + encTitle + ".json";
                printf("[LocalLookup] Querying Cinemeta for '%s' (%s)...\n", title.c_str(), type.c_str());
                auto resp = m_imageHttp.get(metaUrl, 8);
                if (resp.ok()) {
                    rapidjson::Document doc;
                    doc.Parse(resp.body.c_str());
                    if (!doc.HasParseError() && doc.IsObject() && doc.HasMember("metas") && doc["metas"].IsArray()) {
                        auto arr = doc["metas"].GetArray();
                        if (arr.Size() > 0 && arr[0].IsObject() && arr[0].HasMember("poster") && arr[0]["poster"].IsString()) {
                            return arr[0]["poster"].GetString();
                        }
                    }
                }
                return "";
            };

            std::string posterUrl = doCinemetaLookup(qType, qTitle);
            if (posterUrl.empty()) {
                std::string altType = (qType == "movie") ? "series" : "movie";
                posterUrl = doCinemetaLookup(altType, qTitle);
            }

            if (!posterUrl.empty()) {
                printf("[LocalLookup] Found poster URL: %s, downloading...\n", posterUrl.c_str());
                auto imgResp = m_imageHttp.downloadBytes(posterUrl, 8);
                if (imgResp.ok() && imgResp.body.size() >= 128) {
                    imgData = std::move(imgResp.body);
                    if (!urlCacheFile.empty()) writeDiskCache(urlCacheFile, imgData);
                    loadedFromDisk = true;
                    printf("[LocalLookup] Successfully cached poster (%zu bytes)\n", imgData.size());
                } else {
                    printf("[LocalLookup] Failed to download poster image\n");
                }
            } else {
                printf("[LocalLookup] No poster found on Cinemeta for '%s'\n", qTitle.c_str());
            }
        }

        // 4. If not on disk, download via HTTP with 4s timeout using dedicated image client
        if (!loadedFromDisk && !job.url.empty() && job.url.rfind("http", 0) == 0) {
            // Skip known dead/hanging URLs
            if (job.url.find("baby-beamup.club/logo.png") == std::string::npos) {
                auto resp = m_imageHttp.downloadBytes(job.url, job.maxW ? 12 : 6);
                if (resp.ok() && resp.body.size() >= 128) {
                    imgData = std::move(resp.body);
                    if (!urlCacheFile.empty()) {
                        writeDiskCache(urlCacheFile, imgData);
                    }
                }
            }
        }

        // 4. Dispatch to main thread for texture creation
        {
            std::lock_guard<std::mutex> lock(m_downloadedMutex);
            if (!imgData.empty()) {
                DownloadedImage img;
                img.url = job.url;
                img.maxW = job.maxW;
                img.data = std::move(imgData);
                m_downloadedQueue.push_back(std::move(img));
            } else {
                m_loadingPosters.erase(job.url);
                m_failedPosters.insert(job.url);
            }
        }
    }
}

// ─── Cache Management ────────────────────────
void App::cleanCatalogImageCache() {
    DIR* dir = opendir(CACHE_DIR);
    if (dir) {
        struct dirent* ent;
        while ((ent = readdir(dir)) != nullptr) {
            std::string name = ent->d_name;
            if (name == "." || name == "..") continue;
            std::string fullPath = std::string(CACHE_DIR) + "/" + name;
            unlink(fullPath.c_str());
        }
        closedir(dir);
    }
    std::remove(HOME_CACHE);
    if (m_imageCache) {
        m_imageCache->clear();
    }
    {
        std::lock_guard<std::mutex> lock(m_downloadedMutex);
        m_failedPosters.clear();
        m_loadingPosters.clear();
        m_downloadedQueue.clear();
    }
    {
        std::lock_guard<std::mutex> lock(m_downloadQueueMutex);
        m_downloadQueue.clear();
    }
    m_lastCacheCalcTime = 0;
    printf("[App] Catalog image cache and home cache cleaned successfully.\n");
}

void App::refreshHome() {
    printf("[App] Refreshing Home: cleaning caches and reloading catalogs...\n");
    if (m_installThread.joinable()) {
        m_installThread.join();
    }
    if (m_loadingHome) {
        m_homeHttp.cancel();
        if (m_homeLoadingThread.joinable()) {
            m_homeLoadingThread.join();
        }
        m_homeHttp.reset();
        m_loadingHome = false;
    } else if (m_homeLoadingThread.joinable()) {
        m_homeLoadingThread.join();
    }

    m_homeRowIndex = 0;
    m_homeColIndex = 0;
    unlink(HOME_CACHE);
    {
        std::lock_guard<std::mutex> lock(m_homeMutex);
        m_homeCatalogs.clear();
    }
    m_homeDisplayDirty = true;
    loadHomeCatalogs(true);
}

// ─── Data loading ────────────────────────────

void App::loadHomeCatalogs(bool force) {
    if (m_loadingHome) {
        if (!force) return;
        m_homeHttp.cancel();
        if (m_homeLoadingThread.joinable()) {
            m_homeLoadingThread.join();
        }
        m_homeHttp.reset();
        m_loadingHome = false;
    } else {
        if (m_homeLoadingThread.joinable()) {
            m_homeLoadingThread.join();
        }
    }

    m_loadingHome = true;
    {
        // Drop rows of addons that have been disabled or uninstalled
        std::set<std::string> active;
        for (const auto& a : m_addonManager.getAddons()) {
            if (a.enabled) active.insert(a.transportUrl);
        }
        std::lock_guard<std::mutex> lock(m_homeMutex);
        m_homeCatalogs.erase(std::remove_if(m_homeCatalogs.begin(), m_homeCatalogs.end(),
            [&active](const CatalogRow& r) { return !active.count(r.transportUrl); }), m_homeCatalogs.end());
    }
    m_homeDisplayDirty = true;
    m_homeLoadingThread = std::thread([this]() {
        m_addonManager.getHomeCatalogsProgressive("",
            [this](CatalogRow&& row) {
                std::lock_guard<std::mutex> lock(m_homeMutex);
                m_homeCatalogs.erase(std::remove_if(m_homeCatalogs.begin(), m_homeCatalogs.end(),
                    [&row](const CatalogRow& r) {
                        return r.transportUrl == row.transportUrl && r.catalogId == row.catalogId && r.type == row.type;
                    }), m_homeCatalogs.end());
                auto it = std::lower_bound(m_homeCatalogs.begin(), m_homeCatalogs.end(), row,
                    [](const CatalogRow& a, const CatalogRow& b) { return a.sortOrder < b.sortOrder; });
                m_homeCatalogs.insert(it, std::move(row));
                m_homeDisplayDirty = true;
                prequeuePosters(m_homeCatalogs, 2);
            },
            [this]() {
                return !m_loadingHome;
            }
        );

        {
            std::lock_guard<std::mutex> lock(m_homeMutex);
            if (!m_homeCatalogs.empty()) {
                saveHomeCache(HOME_CACHE, m_homeCatalogs);
                prequeuePosters(m_homeCatalogs, 3);
            }
        }
        m_homeDisplayDirty = true;
        m_loadingHome = false;
    });
}

static bool fileExists(const std::string& path) {
    if (path.empty()) return false;
    if (access(path.c_str(), R_OK) == 0) return true;
    if (path.rfind("sdmc:", 0) == 0) {
        return access(path.substr(5).c_str(), R_OK) == 0;
    } else if (path[0] == '/') {
        std::string alt = "sdmc:" + path;
        return access(alt.c_str(), R_OK) == 0;
    }
    return false;
}

static std::string normalizeSdmcPath(const std::string& path) {
    if (path.rfind("sdmc:", 0) == 0) {
        return path.substr(5);
    }
    return path;
}

static std::string findSidecarPoster(const std::string& fullPath, const std::string& currentDir) {
    size_t lastDot = fullPath.rfind('.');
    std::string baseWithoutExt = (lastDot != std::string::npos) ? fullPath.substr(0, lastDot) : fullPath;
    const char* exts[] = {".jpg", ".jpeg", ".png", ".webp", ".JPG", ".JPEG", ".PNG", ".WEBP"};
    for (const char* ext : exts) {
        std::string cand = baseWithoutExt + ext;
        if (fileExists(cand)) return cand;
    }
    const char* folderFiles[] = {
        "/poster.jpg", "/poster.png", "/poster.jpeg", "/poster.webp",
        "/folder.jpg", "/folder.png", "/folder.jpeg", "/folder.webp",
        "/cover.jpg",  "/cover.png",  "/cover.jpeg",  "/cover.webp",
        "/Poster.jpg", "/Poster.png", "/Poster.jpeg",
        "/Folder.jpg", "/Folder.png", "/Folder.jpeg",
        "/Cover.jpg",  "/Cover.png",  "/Cover.jpeg",
        "/default.jpg","/default.png"
    };
    for (const char* f : folderFiles) {
        std::string cand = currentDir + f;
        if (fileExists(cand)) return cand;
    }

    // If only one image exists in currentDir, associate it as poster
    DIR* pdir = opendir(currentDir.c_str());
    if (!pdir && currentDir[0] == '/') {
        std::string alt = "sdmc:" + currentDir;
        pdir = opendir(alt.c_str());
    }
    if (pdir) {
        struct dirent* pent;
        std::string foundImg;
        int imgCount = 0;
        while ((pent = readdir(pdir)) != nullptr) {
            if (pent->d_name[0] == '.') continue;
            std::string pname = pent->d_name;
            size_t pdot = pname.rfind('.');
            if (pdot != std::string::npos) {
                std::string pext = pname.substr(pdot);
                for (char& c : pext) c = (char)tolower((unsigned char)c);
                if (pext == ".jpg" || pext == ".png" || pext == ".jpeg" || pext == ".webp") {
                    foundImg = currentDir + "/" + pname;
                    imgCount++;
                }
            }
        }
        closedir(pdir);
        if (imgCount == 1 && !foundImg.empty() && fileExists(foundImg)) {
            return foundImg;
        }
    }
    return "";
}

struct ParsedVideoInfo {
    std::string searchTitle;
    std::string cleanName;
    std::string type; // "movie" or "series"
    int season = -1;
    int episode = -1;
    int year = -1;
    std::string displayTag; // e.g. "S01E01" or "2024"
};

static ParsedVideoInfo parseVideoFileName(const std::string& rawFileName) {
    ParsedVideoInfo info;
    info.type = "movie";

    std::string filename = rawFileName;
    size_t lastSlash = filename.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
        filename = filename.substr(lastSlash + 1);
    }
    size_t dotPos = filename.rfind('.');
    if (dotPos != std::string::npos) {
        filename = filename.substr(0, dotPos);
    }

    std::string text = filename;
    for (char& c : text) {
        if (c == '.' || c == '_') c = ' ';
    }

    std::regex seRegex(R"(\b[sS]([0-9]{1,2})\s*[eE]([0-9]{1,2})\b)");
    std::smatch m;
    if (std::regex_search(text, m, seRegex)) {
        info.type = "series";
        info.season = std::stoi(m[1].str());
        info.episode = std::stoi(m[2].str());
        char buf[16];
        snprintf(buf, sizeof(buf), "S%02dE%02d", info.season, info.episode);
        info.displayTag = buf;
        size_t matchPos = m.position(0);
        info.searchTitle = text.substr(0, matchPos);
    } else {
        std::regex altSeRegex(R"(\b([0-9]{1,2})x([0-9]{1,2})\b)");
        if (std::regex_search(text, m, altSeRegex)) {
            info.type = "series";
            info.season = std::stoi(m[1].str());
            info.episode = std::stoi(m[2].str());
            char buf[16];
            snprintf(buf, sizeof(buf), "S%02dE%02d", info.season, info.episode);
            info.displayTag = buf;
            size_t matchPos = m.position(0);
            info.searchTitle = text.substr(0, matchPos);
        } else {
            std::regex yearRegex(R"(\b(19[2-9][0-9]|20[0-3][0-9])\b)");
            if (std::regex_search(text, m, yearRegex)) {
                info.type = "movie";
                info.year = std::stoi(m[1].str());
                info.displayTag = std::to_string(info.year);
                size_t matchPos = m.position(0);
                info.searchTitle = text.substr(0, matchPos);
            } else {
                info.searchTitle = text;
            }
        }
    }

    static const std::vector<std::string> junkTags = {
        "1080p", "720p", "480p", "2160p", "4k", "uhd", "bluray", "bdrip", "brrip",
        "web-dl", "webrip", "web", "hdrip", "hdtv", "dvdrip", "x264", "x265", "hevc",
        "h264", "h265", "aac", "ac3", "dts", "repack", "proper", "remux", "amzn",
        "nf", "dsnp", "galaxytv", "yify", "yts", "subita", "ita", "eng", "multi",
        "tgx", "complete", "season", "episode", "dual", "hindi", "english", "telugu",
        "tamil", "torrentgalaxy"
    };

    std::string cleaned;
    std::string word;
    std::istringstream iss(info.searchTitle);
    while (iss >> word) {
        while (!word.empty() && (word.front() == '(' || word.front() == '[' || word.front() == '{')) {
            word.erase(0, 1);
        }
        while (!word.empty() && (word.back() == ')' || word.back() == ']' || word.back() == '}')) {
            word.pop_back();
        }
        std::string lowWord = word;
        for (char& c : lowWord) c = (char)tolower((unsigned char)c);

        bool isJunk = false;
        for (const auto& tag : junkTags) {
            if (lowWord == tag) {
                isJunk = true;
                break;
            }
        }
        if (!isJunk && !word.empty()) {
            if (!cleaned.empty()) cleaned += " ";
            cleaned += word;
        }
    }

    while (!cleaned.empty() && (cleaned.back() == '-' || cleaned.back() == ' ' || cleaned.back() == ':')) {
        cleaned.pop_back();
    }
    while (!cleaned.empty() && (cleaned.front() == '-' || cleaned.front() == ' ')) {
        cleaned.erase(0, 1);
    }

    if (cleaned.empty()) cleaned = info.searchTitle.empty() ? filename : info.searchTitle;
    info.searchTitle = cleaned;

    if (!info.displayTag.empty()) {
        info.cleanName = info.searchTitle + " " + info.displayTag;
    } else {
        info.cleanName = info.searchTitle;
    }

    return info;
}

std::vector<MetaItem> App::scanLocalVideos() {
    std::vector<MetaItem> items;
    std::vector<std::string> searchDirs;
#ifdef __SWITCH__
    searchDirs = {
        "/switch/switchstream/videos",
        "/switch/videos",
        "/videos",
        "/movies"
    };
    mkdir("/switch/switchstream/videos", 0777);
    mkdir("sdmc:/switch/switchstream/videos", 0777);
#else
    searchDirs = {
        "./videos",
        "videos"
    };
    mkdir("videos", 0777);
#endif

    std::unordered_set<std::string> seenDirs;
    std::unordered_set<std::string> seenPaths;
    static const std::unordered_set<std::string> validExts = {
        ".mp4", ".mkv", ".avi", ".mov", ".webm", ".ts", ".m4v", ".flv", ".wmv", ".iso", ".3gp"
    };

    std::function<void(const std::string&, int)> scanDirRecursive = [&](const std::string& currentDir, int depth) {
        if (depth > 6) return;
        DIR* dir = opendir(currentDir.c_str());
        if (!dir && currentDir[0] == '/') {
            std::string alt = "sdmc:" + currentDir;
            dir = opendir(alt.c_str());
        }
        if (!dir) return;

        struct dirent* entry = nullptr;
        while ((entry = readdir(dir)) != nullptr) {
            if (entry->d_name[0] == '.') continue;
            std::string name = entry->d_name;
            std::string fullPath = currentDir + "/" + name;

            // Robust directory check for Switch fatfs/exfat (does not fail on special characters)
            bool isDir = (entry->d_type == DT_DIR);
            if (!isDir && (entry->d_type == 0 || entry->d_type == DT_UNKNOWN)) {
                DIR* testDir = opendir(fullPath.c_str());
                if (!testDir && fullPath[0] == '/') {
                    std::string alt = "sdmc:" + fullPath;
                    testDir = opendir(alt.c_str());
                }
                if (testDir) {
                    isDir = true;
                    closedir(testDir);
                }
            }

            if (isDir) {
                scanDirRecursive(fullPath, depth + 1);
                continue;
            }

            size_t dotPos = name.rfind('.');
            if (dotPos == std::string::npos) continue;
            std::string ext = name.substr(dotPos);
            for (char& c : ext) c = (char)tolower((unsigned char)c);
            if (validExts.find(ext) == validExts.end()) continue;

            // Strict deduplication by normalized path (prevents showing files twice)
            std::string normPath = normalizeSdmcPath(fullPath);
            if (!seenPaths.insert(normPath).second) continue;

            ParsedVideoInfo info = parseVideoFileName(name);

            MetaItem item;
            item.id = "local:" + fullPath;
            item.type = info.type;
            item.name = info.cleanName;
            item.addonName = "Local Media";
            item.description = "Local media file: " + fullPath;
            item.releaseInfo = info.displayTag;

            // Check sidecar poster images or fallback to online lookup
            std::string sidecar = findSidecarPoster(fullPath, currentDir);
            if (!sidecar.empty()) {
                item.poster = sidecar;
            } else {
                item.poster = "local-lookup:" + info.type + ":" + info.searchTitle;
            }

            items.push_back(std::move(item));
        }
        closedir(dir);
    };

    for (const auto& dirPath : searchDirs) {
        std::string normDir = normalizeSdmcPath(dirPath);
        if (!seenDirs.insert(normDir).second) {
            continue;
        }
        scanDirRecursive(dirPath, 0);
    }

    printf("[LocalScan] Discovered %zu unique local video files\n", items.size());
    return items;
}

void App::saveCurrentPlaybackProgress() {
    double pos = m_player.getPosition();
    double dur = m_player.getDuration();
    if (!m_detailMeta.id.empty()) {
        double prog = 0.01;
        if (dur > 10.0 && pos > 0.0) {
            prog = std::clamp(pos / dur, 0.0, 1.0);
        }
        std::string vidId = (!m_currentPlayingEpisodeId.empty()) ? m_currentPlayingEpisodeId : m_detailMeta.id;
        m_library.updateProgress(m_detailMeta.id, m_detailMeta.type,
                                m_detailMeta.name, m_detailMeta.poster,
                                vidId, prog);
        m_library.save(LIB_FILE);
        m_homeDisplayDirty = true;
        printf("[App] Saved watch progress for '%s': %.1f%% (pos=%.1fs, dur=%.1fs)\n",
               m_detailMeta.name.c_str(), prog * 100.0, pos, dur);
    }
}

static bool parseKissKhId(const std::string& id, std::string& outDramaId, int& outEp) {
    if (id.rfind("kisskh:", 0) != 0) return false;
    std::string rest = id.substr(7);
    size_t colon1 = rest.find(':');
    if (colon1 == std::string::npos) {
        outDramaId = rest;
        outEp = 1;
        return !outDramaId.empty();
    }
    outDramaId = rest.substr(0, colon1);
    size_t colon2 = rest.find(':', colon1 + 1);
    if (colon2 == std::string::npos) {
        outEp = 1;
        return !outDramaId.empty();
    }
    std::string epStr = rest.substr(colon2 + 1);
    outEp = atoi(epStr.c_str());
    if (outEp <= 0) outEp = 1;
    return !outDramaId.empty();
}

void App::detailWorkerLoop() {
    while (m_workerRunning) {
        int task = 0;
        std::string type, id, metaName, excludeFilter;
        int s = 1, e = 1;
        int currentGen = 0;

        {
            std::unique_lock<std::mutex> lock(m_workerMutex);
            m_workerCv.wait(lock, [this] { return m_workerTask != 0 || !m_workerRunning; });
            if (!m_workerRunning) break;
            task = m_workerTask;
            type = m_workerType;
            id = m_workerId;
            metaName = m_workerMetaName;
            excludeFilter = m_workerExclude;
            s = m_workerSeason;
            e = m_workerEpisode;
            currentGen = m_workerGen;
            m_workerTask = 0;
        }

        if (task == 1) { // Meta + Streams (Movies/Series)
            MetaResponse resp;
            MetaItem loadedMeta;
            {
                std::lock_guard<std::mutex> lock(m_streamsMutex);
                loadedMeta = m_detailMeta;
            }
            if (m_addonManager.getMeta(type, id, resp)) {
                if (!resp.meta.id.empty()) loadedMeta.id = resp.meta.id;
                if (!resp.meta.type.empty()) loadedMeta.type = resp.meta.type;
                if (!resp.meta.name.empty()) loadedMeta.name = resp.meta.name;
                if (!resp.meta.poster.empty()) loadedMeta.poster = resp.meta.poster;
                if (!resp.meta.background.empty()) loadedMeta.background = resp.meta.background;
                if (!resp.meta.logo.empty()) loadedMeta.logo = resp.meta.logo;
                if (!resp.meta.description.empty()) loadedMeta.description = resp.meta.description;
                if (!resp.meta.releaseInfo.empty()) loadedMeta.releaseInfo = resp.meta.releaseInfo;
                if (!resp.meta.runtime.empty()) loadedMeta.runtime = resp.meta.runtime;
                if (!resp.meta.imdbRating.empty()) loadedMeta.imdbRating = resp.meta.imdbRating;
                if (!resp.meta.genres.empty()) loadedMeta.genres = resp.meta.genres;
                if (!resp.meta.cast.empty()) loadedMeta.cast = resp.meta.cast;
                if (!resp.meta.videos.empty()) loadedMeta.videos = resp.meta.videos;
            }

            // A movie is NOT an episodic TV series, even if an addon (like YaStream)
            // returns a dummy 1-element video array.
            // Only true series and TMDB movie collections should show the episodic list!
            bool isLiveTv = (id.rfind("zee5:", 0) == 0 || id.rfind("sliv:", 0) == 0 || id.rfind("mx:", 0) == 0 ||
                             loadedMeta.id.rfind("zee5:", 0) == 0 || loadedMeta.id.rfind("sliv:", 0) == 0 || loadedMeta.id.rfind("mx:", 0) == 0 ||
                             ((type == "channel" || loadedMeta.type == "channel") && id.rfind("yt_id:", 0) != 0));
            bool isCollection = !isLiveTv && (id.rfind("ctmdb.", 0) == 0 || loadedMeta.type == "collections" || type == "collections");
            // A YouTube channel's uploads are listed like episodes
            bool isYouTube = id.rfind("yt_id:", 0) == 0;
            bool isSeries = !isLiveTv && (loadedMeta.type == "series" || (isYouTube && !loadedMeta.videos.empty()) || (loadedMeta.type == "tv" && !loadedMeta.videos.empty()) || type == "series");
            if ((loadedMeta.type == "movie" && !isCollection) || isLiveTv) {
                loadedMeta.videos.clear();
            }

            // Immediately display metadata for movies so details appear instantly
            if (!isSeries && !isCollection) {
                std::lock_guard<std::mutex> lock(m_streamsMutex);
                if (m_detailGeneration.load() == currentGen) {
                    m_detailMeta = loadedMeta;
                    m_detailEpisodes.clear();
                    m_detailSeasons.clear();
                    m_detailFocus = DetailFocus::STREAMS;
                    m_loadingDetail = false;
                }
            }

            if ((isSeries || isCollection) && !loadedMeta.videos.empty()) {
                std::vector<Video> sortedEps = loadedMeta.videos;
                std::stable_sort(sortedEps.begin(), sortedEps.end(), [isYouTube](const Video& a, const Video& b) {
                    if (isYouTube) return a.released > b.released; // newest first
                    if (a.season != b.season) return a.season < b.season;
                    return a.episode < b.episode;
                });

                // Build sorted unique season list
                std::vector<int> seasons;
                for (auto& v : sortedEps) {
                    if (seasons.empty() || seasons.back() != v.season)
                        seasons.push_back(v.season);
                }

                std::string firstEpId;
                int firstSeason = 1, firstEpisode = 1;
                if (!sortedEps.empty()) {
                    firstEpId = sortedEps[0].id;
                    firstSeason = sortedEps[0].season > 0 ? sortedEps[0].season : 1;
                    firstEpisode = sortedEps[0].episode > 0 ? sortedEps[0].episode : 1;
                }

                std::string metaName = loadedMeta.name;

                {
                    std::lock_guard<std::mutex> lock(m_streamsMutex);
                    if (m_detailGeneration.load() != currentGen) continue;
                    m_detailEpisodes    = std::move(sortedEps);
                    m_detailSeasons     = std::move(seasons);
                    m_detailSeasonFilter = 0;
                    m_detailEpisodeIndex = 0;
                    m_detailFocus        = DetailFocus::EPISODES;
                    m_detailMeta        = std::move(loadedMeta);
                    m_currentPlayingEpisodeId = firstEpId;
                    m_loadingStreams    = true;
                    m_loadingDetail     = false;
                }

                if (!firstEpId.empty()) {
                    bool singleSource = (!isCollection && m_detailFromStreamAndCatalogAddon && !m_detailShowAllAddons);
                    std::string onlyAddon = singleSource ? (!m_detailOriginAddonUrl.empty() ? m_detailOriginAddonUrl : m_detailOriginAddonName) : "";
                    std::string streamType = isCollection ? "movie" : type;
                    if (firstEpId.rfind("tt", 0) == 0 && firstEpId.find(':') == std::string::npos) {
                        streamType = "movie";
                    }
                    auto rawStreams = m_addonManager.getAllStreams(streamType, firstEpId, onlyAddon);
                    if (rawStreams.empty() && singleSource) {
                        printf("[Detail] onlyAddon '%s' returned 0 streams; falling back to all stream providers\n", onlyAddon.c_str());
                        singleSource = false;
                        rawStreams = m_addonManager.getAllStreams(streamType, firstEpId, "");
                    }

                    // Direct KissKH CDN injection
                    std::string kissDramaId;
                    int kissEp = 1;
                    if (parseKissKhId(firstEpId, kissDramaId, kissEp)) {
                        Stream directKiss;
                        directKiss.url = "https://dramayo.stream/hls/d1-" + kissDramaId + "-" + std::to_string(kissEp) + "/playlist.m3u8";
                        directKiss.name = "yastream\nkisskh";
                        directKiss.title = "KissKH • 1080p HLS (Direct CDN)";
                        directKiss.addonName = "yastream";
                        rawStreams.insert(rawStreams.begin(), directKiss);
                    }

                    if (!singleSource && !isYouTube && firstEpId.rfind("tt", 0) != 0) {
                        std::string targetImdb;
                        if (isCollection) {
                            std::string movieTitle = !sortedEps.empty() && !sortedEps[0].title.empty() ? sortedEps[0].title : metaName;
                            targetImdb = resolveImdbIdFromCinemeta(m_http, "movie", movieTitle);
                        } else if (!loadedMeta.imdb_id.empty() && loadedMeta.imdb_id.rfind("tt", 0) == 0) {
                            targetImdb = loadedMeta.imdb_id;
                        } else if (!metaName.empty()) {
                            targetImdb = resolveImdbIdFromCinemeta(m_http, type, metaName);
                        }
                        if (!targetImdb.empty()) {
                            std::string streamTarget = isCollection ? targetImdb : (targetImdb + ":" + std::to_string(firstSeason) + ":" + std::to_string(firstEpisode));
                            auto imdbStreams = m_addonManager.getAllStreams(isCollection ? "movie" : type, streamTarget);
                            for (auto& sItem : imdbStreams) {
                                rawStreams.push_back(std::move(sItem));
                            }
                        }
                    }
                    std::vector<Stream> loadedStreams;
                    std::unordered_set<std::string> seenUrls;
                    for (const auto& s : rawStreams) {
                        bool isTorrentStream = !s.infoHash.empty() || s.url.rfind("magnet:", 0) == 0;
                        if (isTorrentStream) {
                            if (!m_addonManager.getEnableTorrents()) continue;
                            if (isFourKOrHigher(s)) continue;
                            static const std::string DEFAULT_MAGNET_TRACKERS =
                                "&tr=udp%3A%2F%2Ftracker.opentrackr.org%3A1337%2Fannounce"
                                "&tr=udp%3A%2F%2Fopen.demonii.com%3A1337%2Fannounce"
                                "&tr=udp%3A%2F%2Fopen.stealth.si%3A80%2Fannounce"
                                "&tr=udp%3A%2F%2Ftracker.torrent.eu.org%3A451%2Fannounce"
                                "&tr=udp%3A%2F%2Fexplodie.org%3A6969%2Fannounce";

                            if (!s.url.empty()) {
                                Stream conv = s;
                                if (conv.url.rfind("magnet:", 0) == 0 && conv.url.find("opentrackr.org") == std::string::npos) {
                                    conv.url += DEFAULT_MAGNET_TRACKERS;
                                }
                                if (seenUrls.insert(conv.url).second) {
                                    loadedStreams.push_back(conv);
                                }
                            } else if (!s.infoHash.empty()) {
                                Stream conv = s;
                                conv.url = "magnet:?xt=urn:btih:" + s.infoHash + DEFAULT_MAGNET_TRACKERS + s.trackers;
                                if (seenUrls.insert("btih:" + s.infoHash).second) {
                                    loadedStreams.push_back(conv);
                                }
                            }
                        } else {
                            if (!s.url.empty()) {
                                bool isHttp = s.url.rfind("http", 0) == 0;
                                if (!isHttp) continue;
                                if (seenUrls.insert(s.url).second) {
                                    loadedStreams.push_back(s);
                                }
                            } else if (!s.ytId.empty()) {
                                Stream conv = s;
                                conv.url = "https://www.youtube.com/watch?v=" + s.ytId;
                                if (seenUrls.insert(conv.url).second) {
                                    loadedStreams.push_back(conv);
                                }
                            }
                        }
                    }

                    {
                        std::lock_guard<std::mutex> lock(m_streamsMutex);
                        if (m_detailGeneration.load() != currentGen) continue;
                        m_detailStreams = std::move(loadedStreams);
                        m_loadingStreams = false;
                    }
                } else {
                    std::lock_guard<std::mutex> lock(m_streamsMutex);
                    m_loadingStreams = false;
                }
                continue;
            }

            bool singleSource = (m_detailFromStreamAndCatalogAddon && !m_detailShowAllAddons);
            std::string onlyAddon = singleSource ? (!m_detailOriginAddonUrl.empty() ? m_detailOriginAddonUrl : m_detailOriginAddonName) : "";

            std::string queryMovieId = (!loadedMeta.imdb_id.empty() && loadedMeta.imdb_id.rfind("tt", 0) == 0) ? loadedMeta.imdb_id : id;
            if (queryMovieId.rfind("kisskh:", 0) == 0 && queryMovieId.find(':', 7) == std::string::npos) {
                queryMovieId += ":1:1";
            }
            auto rawStreams = m_addonManager.getAllStreams(type, queryMovieId, onlyAddon);
            if (rawStreams.empty() && singleSource) {
                printf("[Detail] onlyAddon '%s' returned 0 streams; falling back to all stream providers\n", onlyAddon.c_str());
                singleSource = false;
                rawStreams = m_addonManager.getAllStreams(type, queryMovieId, "");
            }

            // Direct KissKH CDN injection
            std::string kissDramaId;
            int kissEp = 1;
            if (parseKissKhId(id, kissDramaId, kissEp)) {
                Stream directKiss;
                directKiss.url = "https://dramayo.stream/hls/d1-" + kissDramaId + "-" + std::to_string(kissEp) + "/playlist.m3u8";
                directKiss.name = "yastream\nkisskh";
                directKiss.title = "KissKH • 1080p HLS (Direct CDN)";
                directKiss.addonName = "yastream";
                rawStreams.insert(rawStreams.begin(), directKiss);
            }

            if (!singleSource && queryMovieId.rfind("tt", 0) != 0 && queryMovieId.rfind("yt_id:", 0) != 0) {
                std::string resolvedImdb;
                if (!loadedMeta.imdb_id.empty() && loadedMeta.imdb_id.rfind("tt", 0) == 0) {
                    resolvedImdb = loadedMeta.imdb_id;
                } else if (!loadedMeta.name.empty()) {
                    resolvedImdb = resolveImdbIdFromCinemeta(m_http, type, loadedMeta.name);
                }
                if (!resolvedImdb.empty() && resolvedImdb != queryMovieId) {
                    auto imdbStreams = m_addonManager.getAllStreams(type, resolvedImdb);
                    for (auto& sItem : imdbStreams) {
                        rawStreams.push_back(std::move(sItem));
                    }
                }
            }
            std::vector<Stream> loadedStreams;
            std::unordered_set<std::string> seenUrls;
            for (const auto& s : rawStreams) {
                bool isTorrentStream = !s.infoHash.empty() || s.url.rfind("magnet:", 0) == 0;
                if (isTorrentStream) {
                    if (!m_addonManager.getEnableTorrents()) continue;
                    if (isFourKOrHigher(s)) {
                        printf("[Streams] Skipping 4K/UHD torrent stream: %s (%s)\n", s.name.c_str(), s.title.c_str());
                        continue;
                    }
                    static const std::string DEFAULT_MAGNET_TRACKERS =
                        "&tr=udp%3A%2F%2Ftracker.opentrackr.org%3A1337%2Fannounce"
                        "&tr=udp%3A%2F%2Fopen.demonii.com%3A1337%2Fannounce"
                        "&tr=udp%3A%2F%2Fopen.stealth.si%3A80%2Fannounce"
                        "&tr=udp%3A%2F%2Ftracker.torrent.eu.org%3A451%2Fannounce"
                        "&tr=udp%3A%2F%2Fexplodie.org%3A6969%2Fannounce";

                    if (!s.url.empty()) {
                        Stream conv = s;
                        if (conv.url.rfind("magnet:", 0) == 0 && conv.url.find("opentrackr.org") == std::string::npos) {
                            conv.url += DEFAULT_MAGNET_TRACKERS;
                        }
                        if (seenUrls.insert(conv.url).second) {
                            loadedStreams.push_back(conv);
                        }
                    } else if (!s.infoHash.empty()) {
                        Stream conv = s;
                        conv.url = "magnet:?xt=urn:btih:" + s.infoHash + DEFAULT_MAGNET_TRACKERS + s.trackers;
                        if (seenUrls.insert("btih:" + s.infoHash).second) {
                            loadedStreams.push_back(conv);
                        }
                    }
                } else {
                    if (!s.url.empty()) {
                        bool isHttp = s.url.rfind("http", 0) == 0;
                        if (!isHttp) continue;
                        if (seenUrls.insert(s.url).second) {
                            loadedStreams.push_back(s);
                        }
                    } else if (!s.ytId.empty()) {
                        Stream conv = s;
                        conv.url = "https://www.youtube.com/watch?v=" + s.ytId;
                        if (seenUrls.insert(conv.url).second) {
                            loadedStreams.push_back(conv);
                        }
                    }
                }
            }

            {
                std::lock_guard<std::mutex> lock(m_streamsMutex);
                if (m_detailGeneration.load() != currentGen) continue;
                m_detailMeta = std::move(loadedMeta);
                m_detailStreams = std::move(loadedStreams);
                m_detailEpisodes.clear();
                m_detailSeasons.clear();
                m_detailFocus = DetailFocus::STREAMS;
                m_loadingStreams = false;
                m_loadingDetail = false;
            }
        } else if (task == 2) { // Episode Streams
            bool isCollection = (m_detailMeta.id.rfind("ctmdb.", 0) == 0 || m_detailMeta.type == "collections" || m_workerType == "collections");
            std::string streamType = isCollection ? "movie" : type;
            if (id.rfind("tt", 0) == 0 && id.find(':') == std::string::npos) {
                streamType = "movie";
            }
            bool singleSource = (!isCollection && m_detailFromStreamAndCatalogAddon && !m_detailShowAllAddons);
            std::string onlyAddon = singleSource ? (!m_detailOriginAddonUrl.empty() ? m_detailOriginAddonUrl : m_detailOriginAddonName) : "";
            auto rawStreams = m_addonManager.getAllStreams(streamType, id, onlyAddon);
            if (rawStreams.empty() && singleSource) {
                printf("[Detail] onlyAddon '%s' returned 0 streams; falling back to all stream providers\n", onlyAddon.c_str());
                singleSource = false;
                rawStreams = m_addonManager.getAllStreams(streamType, id, "");
            }

            // Direct KissKH CDN injection
            std::string kissDramaId;
            int kissEp = 1;
            if (parseKissKhId(id, kissDramaId, kissEp)) {
                Stream directKiss;
                directKiss.url = "https://dramayo.stream/hls/d1-" + kissDramaId + "-" + std::to_string(kissEp) + "/playlist.m3u8";
                directKiss.name = "yastream\nkisskh";
                directKiss.title = "KissKH • 1080p HLS (Direct CDN)";
                directKiss.addonName = "yastream";
                rawStreams.insert(rawStreams.begin(), directKiss);
            }

            if (!singleSource && id.rfind("tt", 0) != 0 && id.rfind("yt_id:", 0) != 0) {
                std::string resolvedImdb;
                if (isCollection) {
                    std::string movieTitle;
                    if (const Video* ep = currentEpisode()) {
                        movieTitle = ep->title;
                    }
                    if (!movieTitle.empty()) {
                        resolvedImdb = resolveImdbIdFromCinemeta(m_http, "movie", movieTitle);
                    }
                } else if (!m_detailMeta.imdb_id.empty() && m_detailMeta.imdb_id.rfind("tt", 0) == 0) {
                    resolvedImdb = m_detailMeta.imdb_id;
                } else if (!m_detailMeta.name.empty()) {
                    resolvedImdb = resolveImdbIdFromCinemeta(m_http, type, m_detailMeta.name);
                }
                if (!resolvedImdb.empty()) {
                    std::string targetEp = resolvedImdb;
                    if (!isCollection && (type == "series" || type == "tv")) {
                        int s = 1, e = 1;
                        if (const Video* ep = currentEpisode()) {
                            s = ep->season > 0 ? ep->season : 1;
                            e = ep->episode > 0 ? ep->episode : 1;
                        }
                        targetEp += ":" + std::to_string(s) + ":" + std::to_string(e);
                    }
                    auto imdbStreams = m_addonManager.getAllStreams(isCollection ? "movie" : type, targetEp);
                    for (auto& sItem : imdbStreams) {
                        rawStreams.push_back(std::move(sItem));
                    }
                }
            }
            std::vector<Stream> loadedStreams;
            std::unordered_set<std::string> seenUrls;
            for (const auto& s : rawStreams) {
                bool isTorrentStream = !s.infoHash.empty() || s.url.rfind("magnet:", 0) == 0;
                if (isTorrentStream) {
                    if (!m_addonManager.getEnableTorrents()) continue;
                    if (isFourKOrHigher(s)) {
                        printf("[Streams] Skipping 4K/UHD torrent stream: %s (%s)\n", s.name.c_str(), s.title.c_str());
                        continue;
                    }
                    static const std::string DEFAULT_MAGNET_TRACKERS =
                        "&tr=udp%3A%2F%2Ftracker.opentrackr.org%3A1337%2Fannounce"
                        "&tr=udp%3A%2F%2Fopen.demonii.com%3A1337%2Fannounce"
                        "&tr=udp%3A%2F%2Fopen.stealth.si%3A80%2Fannounce"
                        "&tr=udp%3A%2F%2Ftracker.torrent.eu.org%3A451%2Fannounce"
                        "&tr=udp%3A%2F%2Fexplodie.org%3A6969%2Fannounce";

                    if (!s.url.empty()) {
                        Stream modified = s;
                        if (modified.url.rfind("magnet:", 0) == 0 && modified.url.find("opentrackr.org") == std::string::npos) {
                            modified.url += DEFAULT_MAGNET_TRACKERS;
                        }
                        if (seenUrls.insert(modified.url).second) {
                            loadedStreams.push_back(modified);
                        }
                    } else if (!s.infoHash.empty()) {
                        Stream modified = s;
                        modified.url = "magnet:?xt=urn:btih:" + s.infoHash + DEFAULT_MAGNET_TRACKERS + s.trackers;
                        if (seenUrls.insert("btih:" + s.infoHash).second) {
                            loadedStreams.push_back(modified);
                        }
                    }
                } else {
                    if (!s.url.empty() || !s.externalUrl.empty()) {
                        std::string checkUrl = !s.url.empty() ? s.url : s.externalUrl;
                        if (seenUrls.insert(checkUrl).second) {
                            loadedStreams.push_back(s);
                        }
                    }
                }
            }
            
            {
                std::lock_guard<std::mutex> lock(m_streamsMutex);
                if (m_detailGeneration.load() != currentGen) continue;
                m_detailStreams = std::move(loadedStreams);
                m_loadingStreams = false;
            }
        } else if (task == 3) { // Additional streams (from all other addons)
            printf("[Streams] Loading additional streams excluding origin: %s\n", excludeFilter.c_str());
            std::string queryId = id;
            if (type == "movie" && queryId.rfind("kisskh:", 0) == 0 && queryId.find(':', 7) == std::string::npos) {
                queryId += ":1:1";
            }
            auto extraStreams = m_addonManager.getAllStreams(type, queryId, "", excludeFilter);

            // Also resolve IMDb if not tt ID
            if (id.rfind("tt", 0) != 0 && id.rfind("yt_id:", 0) != 0) {
                std::string resolvedImdb;
                bool isCollection = (type == "collections" || id.rfind("ctmdb.", 0) == 0);
                if (isCollection) {
                    std::string movieTitle;
                    {
                        std::lock_guard<std::mutex> lock(m_streamsMutex);
                        if (const Video* ep = currentEpisode()) {
                            movieTitle = ep->title;
                        }
                    }
                    if (!movieTitle.empty()) {
                        resolvedImdb = resolveImdbIdFromCinemeta(m_http, "movie", movieTitle);
                    }
                } else {
                    {
                        std::lock_guard<std::mutex> lock(m_streamsMutex);
                        if (!m_detailMeta.imdb_id.empty() && m_detailMeta.imdb_id.rfind("tt", 0) == 0) {
                            resolvedImdb = m_detailMeta.imdb_id;
                        }
                    }
                    if (resolvedImdb.empty() && !metaName.empty()) {
                        resolvedImdb = resolveImdbIdFromCinemeta(m_http, type, metaName);
                    }
                }

                if (!resolvedImdb.empty()) {
                    std::string targetId = resolvedImdb;
                    if (!isCollection && (type == "series" || type == "tv")) {
                        targetId += ":" + std::to_string(s) + ":" + std::to_string(e);
                    }
                    auto imdbStreams = m_addonManager.getAllStreams(isCollection ? "movie" : type, targetId, "", excludeFilter);
                    for (auto& sItem : imdbStreams) {
                        extraStreams.push_back(std::move(sItem));
                    }
                }
            }

            std::vector<Stream> converted;
            for (const auto& st : extraStreams) {
                bool isTorrentStream = !st.infoHash.empty() || st.url.rfind("magnet:", 0) == 0;
                if (isTorrentStream) {
                    if (!m_addonManager.getEnableTorrents()) continue;
                    if (isFourKOrHigher(st)) continue;
                    static const std::string DEFAULT_MAGNET_TRACKERS =
                        "&tr=udp%3A%2F%2Ftracker.opentrackr.org%3A1337%2Fannounce"
                        "&tr=udp%3A%2F%2Fopen.demonii.com%3A1337%2Fannounce"
                        "&tr=udp%3A%2F%2Fopen.stealth.si%3A80%2Fannounce"
                        "&tr=udp%3A%2F%2Ftracker.torrent.eu.org%3A451%2Fannounce"
                        "&tr=udp%3A%2F%2Fexplodie.org%3A6969%2Fannounce";
                    if (!st.url.empty()) {
                        Stream conv = st;
                        if (conv.url.rfind("magnet:", 0) == 0 && conv.url.find("opentrackr.org") == std::string::npos) {
                            conv.url += DEFAULT_MAGNET_TRACKERS;
                        }
                        converted.push_back(conv);
                    } else if (!st.infoHash.empty()) {
                        Stream conv = st;
                        conv.url = "magnet:?xt=urn:btih:" + st.infoHash + DEFAULT_MAGNET_TRACKERS + st.trackers;
                        converted.push_back(conv);
                    }
                } else {
                    if (!st.url.empty()) {
                        if (st.url.rfind("http", 0) == 0) converted.push_back(st);
                    } else if (!st.ytId.empty()) {
                        Stream conv = st;
                        conv.url = "https://www.youtube.com/watch?v=" + st.ytId;
                        converted.push_back(conv);
                    }
                }
            }

            {
                std::lock_guard<std::mutex> lock(m_streamsMutex);
                if (m_detailGeneration.load() != currentGen) continue;

                std::unordered_set<std::string> seen;
                for (const auto& sItem : m_detailStreams) {
                    seen.insert(!sItem.url.empty() ? sItem.url : sItem.infoHash);
                }
                for (auto& sItem : converted) {
                    std::string key = !sItem.url.empty() ? sItem.url : sItem.infoHash;
                    if (!key.empty() && seen.insert(key).second) {
                        m_detailStreams.push_back(std::move(sItem));
                    }
                }
                m_loadingStreams = false;
            }
        }
    }
}

void App::loadDetail(const std::string& type, const std::string& id) {
    if (id.rfind("local:", 0) == 0) {
        m_loadingDetail = false;
        m_loadingStreams = false;
        m_detailEpisodeSelected = false;
        m_currentPlayingEpisodeId.clear();
        m_detailEpisodeIndex = 0;
        m_detailStreamIndex = 0;
        m_detailSeasonFilter = 0;

        std::string filePath = id.substr(6);
        Stream localStream;
        localStream.url = filePath;
        localStream.name = "Local File";
        localStream.title = "Direct Playback (" + filePath + ")";
        localStream.addonName = "Local Media";

        {
            std::lock_guard<std::mutex> lock(m_streamsMutex);
            m_detailStreams.clear();
            m_detailStreams.push_back(localStream);
            m_detailEpisodes.clear();
            m_detailSeasons.clear();
            m_detailFocus = DetailFocus::STREAMS;
            ++m_detailGeneration;
        }
        return;
    }

    m_loadingDetail = true;
    m_loadingStreams = true;
    m_detailEpisodeSelected = false;
    m_currentPlayingEpisodeId.clear();
    m_detailEpisodeIndex = 0;
    m_detailStreamIndex = 0;
    m_detailSeasonFilter = 0;
    int currentGen;
    {
        std::lock_guard<std::mutex> lock(m_streamsMutex);
        m_detailStreams.clear();
        m_detailEpisodes.clear();
        m_detailFocus = DetailFocus::STREAMS;
        currentGen = ++m_detailGeneration;
        if (m_detailMeta.id != id) {
            m_detailMeta = MetaItem();
            m_detailMeta.id = id;
            m_detailMeta.type = type;
        }
    }

    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        m_workerTask = 1; // Meta + Streams
        m_workerType = type;
        m_workerId = id;
        m_workerGen = currentGen;
    }
    m_workerCv.notify_one();
}

void App::loadEpisodeStreams(const std::string& epId) {
    if (epId.empty()) return;
    int currentGen;
    std::string epType;
    {
        std::lock_guard<std::mutex> lock(m_streamsMutex);
        m_currentPlayingEpisodeId = epId;
        m_detailStreams.clear();
        m_detailStreamIndex = 0;
        m_loadingStreams = true;
        currentGen = ++m_detailGeneration;
        epType = m_detailMeta.type;
    }

    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        m_workerTask = 2; // Episode streams
        m_workerType = epType;
        m_workerId = epId;
        m_workerGen = currentGen;
    }
    m_workerCv.notify_one();
}

void App::loadAdditionalStreams() {
    int currentGen = m_detailGeneration.load();
    std::string type = m_detailMeta.type;
    std::string id = (!m_currentPlayingEpisodeId.empty()) ? m_currentPlayingEpisodeId : m_detailMeta.id;
    std::string metaName = m_detailMeta.name;
    int s = 1, e = 1;
    {
        std::lock_guard<std::mutex> lock(m_streamsMutex);
        if (const Video* ep = currentEpisode()) {
            s = ep->season > 0 ? ep->season : 1;
            e = ep->episode > 0 ? ep->episode : 1;
        }
        m_loadingStreams = true;
    }

    std::string excludeFilter = !m_detailOriginAddonUrl.empty() ? m_detailOriginAddonUrl : m_detailOriginAddonName;

    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        m_workerTask = 3;
        m_workerType = type;
        m_workerId = id;
        m_workerMetaName = metaName;
        m_workerExclude = excludeFilter;
        m_workerSeason = s;
        m_workerEpisode = e;
        m_workerGen = currentGen;
    }
    m_workerCv.notify_one();
}

void App::filterStreamsToOriginAddon() {
    std::lock_guard<std::mutex> lock(m_streamsMutex);
    std::string originName = m_detailOriginAddonName;
    for (char& c : originName) c = (char)tolower((unsigned char)c);
    std::string originUrl = m_detailOriginAddonUrl;
    for (char& c : originUrl) c = (char)tolower((unsigned char)c);

    std::vector<Stream> filtered;
    for (const auto& s : m_detailStreams) {
        std::string sAddon = s.addonName;
        for (char& c : sAddon) c = (char)tolower((unsigned char)c);
        std::string sName = s.name;
        for (char& c : sName) c = (char)tolower((unsigned char)c);

        bool matchesOrigin = false;
        if (!originName.empty() && (sAddon.find(originName) != std::string::npos || originName.find(sAddon) != std::string::npos ||
                                    sName.find(originName) != std::string::npos)) {
            matchesOrigin = true;
        }
        if (!originUrl.empty() && (sAddon.find(originUrl) != std::string::npos || sName.find(originUrl) != std::string::npos)) {
            matchesOrigin = true;
        }
        if (sName.find("yastream") != std::string::npos || sName.find("kisskh") != std::string::npos) {
            if (originName.find("yastream") != std::string::npos || originName.find("kisskh") != std::string::npos ||
                originUrl.find("yastream") != std::string::npos || originUrl.find("kisskh") != std::string::npos) {
                matchesOrigin = true;
            }
        }
        if (matchesOrigin) {
            filtered.push_back(s);
        }
    }
    if (!filtered.empty()) {
        m_detailStreams = std::move(filtered);
    }
    if (m_detailStreamIndex >= (int)m_detailStreams.size()) {
        m_detailStreamIndex = 0;
    }
}

void App::startTorrentPolling() {
    {
        std::lock_guard<std::mutex> lock(m_torrentMutex);
        if (m_torrentPollingActive) return;
        m_torrentPollingActive = true;
        m_torrentStatString = "Connecting to peers...";
        m_torrentPeers = 0;
        m_torrentSpeed = 0.0;
        m_torrentPreloadPercent = -1;
    }

    if (m_torrentPollingThread.joinable()) {
        m_torrentPollingThread.join();
    }

    m_torrentPollingThread = std::thread([this]() {
        printf("[App] Native Torrent stats polling thread started.\n");
        while (true) {
            if (m_shuttingDown) break;

            bool active = false;
            {
                std::lock_guard<std::mutex> lock(m_torrentMutex);
                active = m_torrentPollingActive;
            }

            if (!active || m_screen != Screen::PLAYER) {
                break;
            }

            if (m_player.getPosition() > 0.01) {
                break;
            }

            if (TorrentStream::instance().isActive()) {
                auto stats = TorrentStream::instance().getStats();
                int pct = -1;
                if (stats.piecesTotal > 0) {
                    pct = (int)((stats.piecesDone * 100) / stats.piecesTotal);
                }
                {
                    std::lock_guard<std::mutex> lock(m_torrentMutex);
                    m_torrentStatString = stats.statusStr;
                    m_torrentPeers = stats.livePeers;
                    m_torrentSpeed = stats.speedMBps * 1024.0 * 1024.0;
                    m_torrentPreloadPercent = pct;
                }
            }

            // Interruptible sleep — wakes immediately on shutdown signal
            {
                std::unique_lock<std::mutex> lk(m_shutdownMtx);
                m_shutdownCv.wait_for(lk, std::chrono::milliseconds(500),
                                      [this] { return m_shuttingDown.load(); });
            }
            if (m_shuttingDown) break;
        }

        {
            std::lock_guard<std::mutex> lock(m_torrentMutex);
            m_torrentPollingActive = false;
        }
        printf("[App] Native Torrent stats polling thread finished.\n");
    });
}

// Back to the screen the video was started from
void App::leavePlayer() {
    const bool youtubeVideo = m_detailMeta.id.rfind(youtube::ID_PREFIX, 0) == 0;
    m_screen = youtubeVideo ? m_ytReturn : Screen::DETAIL;
    m_libraryDirty = true;
    m_homeDisplayDirty = true;
}

void App::playStream(const Stream& stream) {
    const std::string youtubeId = youtube::videoIdFromUrl(stream.url);
    if (!youtubeId.empty()) return openYouTube(youtubeId, nullptr);

    std::string playUrl = stream.url;
    if (playUrl.empty() && !stream.infoHash.empty()) {
        static const std::string DEFAULT_MAGNET_TRACKERS =
            "&tr=udp%3A%2F%2Ftracker.opentrackr.org%3A1337%2Fannounce"
            "&tr=udp%3A%2F%2Fopen.demonii.com%3A1337%2Fannounce"
            "&tr=udp%3A%2F%2Fopen.stealth.si%3A80%2Fannounce"
            "&tr=udp%3A%2F%2Ftracker.torrent.eu.org%3A451%2Fannounce"
            "&tr=udp%3A%2F%2Fexplodie.org%3A6969%2Fannounce";
        playUrl = "magnet:?xt=urn:btih:" + stream.infoHash + DEFAULT_MAGNET_TRACKERS + stream.trackers;
    }

    if (playUrl.empty()) {
        printf("[playStream] ERROR: stream URL is empty, name=%s\n", stream.name.c_str());
        return;
    }
    // Guard against non-playable URLs that somehow slipped through
    bool isPlayable = playUrl.rfind("http", 0) == 0 ||
                      playUrl.rfind("magnet:", 0) == 0 ||
                      playUrl.rfind("/", 0) == 0 ||
                      playUrl.rfind("sdmc:", 0) == 0 ||
                      playUrl.rfind("./", 0) == 0;
    if (!isPlayable) {
        printf("[playStream] ERROR: unplayable URL scheme: %s\n", playUrl.substr(0,60).c_str());
        return;
    }

    bool isTorrent = (!stream.infoHash.empty() || playUrl.rfind("magnet:", 0) == 0);
    if (isTorrent && isFourKOrHigher(stream)) {
        printf("[playStream] Blocked 4K/UHD torrent stream: %s (%s)\n", stream.name.c_str(), stream.title.c_str());
        return;
    }

    // Debounce rapid duplicate clicks on the exact same stream (< 1000ms)
    static uint32_t s_lastPlayTime = 0;
    static std::string s_lastPlayUrl = "";
    uint32_t now = SDL_GetTicks();
    if (playUrl == s_lastPlayUrl && (now - s_lastPlayTime < 1000)) {
        printf("[playStream] Debouncing rapid duplicate click on same stream\n");
        return;
    }
    s_lastPlayTime = now;
    s_lastPlayUrl = playUrl;

    // Stop any previous playback session cleanly before starting new stream
    m_player.stop();

    m_showSubList = false;
    m_subAddonMode = false;
    m_subAddonLoading = false;
    {
        std::lock_guard<std::mutex> lock(m_subMutex);
        m_addonSubtitles.clear();
    }
    m_currentPlayingType = m_detailMeta.type;
    if (m_currentPlayingType == "series" && !m_currentPlayingEpisodeId.empty()) {
        m_currentPlayingId = m_currentPlayingEpisodeId;
    } else {
        m_currentPlayingId = m_detailMeta.id;
    }

    // Check saved progress to resume playback
    const LibraryItem* existingItem = m_library.getItem(m_detailMeta.id);
    if (existingItem && existingItem->progress > 0.02 && existingItem->progress < 0.95) {
        if (m_detailMeta.type != "series" || existingItem->videoId.empty() || existingItem->videoId == m_currentPlayingEpisodeId || m_currentPlayingEpisodeId.empty()) {
            m_needsResume = true;
            m_resumeProgress = existingItem->progress;
            printf("[App] Found saved progress for '%s': %.1f%% - will resume on load\n",
                   m_detailMeta.name.c_str(), existingItem->progress * 100.0);
        } else {
            m_needsResume = false;
            m_resumeProgress = 0.0;
        }
    } else {
        m_needsResume = false;
        m_resumeProgress = 0.0;
    }

    if (!existingItem || existingItem->progress <= 0.01) {
        std::string vidId = (!m_currentPlayingEpisodeId.empty()) ? m_currentPlayingEpisodeId : m_detailMeta.id;
        m_library.updateProgress(m_detailMeta.id, m_detailMeta.type,
                                  m_detailMeta.name, m_detailMeta.poster,
                                  vidId, 0.01);
        m_library.save(LIB_FILE);
    }

    {
        std::lock_guard<std::mutex> lock(m_torrentMutex);
        m_lastPlayingMagnet = "";
        m_pendingTorrentPlay = false;
        m_torrentPollingActive = false;
    }

    if (playUrl.rfind("magnet:", 0) == 0) {
        {
            std::lock_guard<std::mutex> lock(m_torrentMutex);
            m_lastPlayingMagnet = playUrl;
            m_torrentStatString = "Connecting to trackers...";
            m_torrentPeers = 0;
            m_torrentSpeed = 0.0;
            m_torrentPreloadPercent = 0;
            m_torrentFailed = false;
            m_torrentErrorMsg.clear();
        }

        m_screen = Screen::PLAYER;
        m_osdShowTime = SDL_GetTicks();
        m_torrentBuffering = true;

        printf("[App] Starting native BitTorrent engine asynchronously for: %s (fileIndex: %d)\n",
               playUrl.substr(0, 60).c_str(), stream.fileIdx);

        std::string headers = stream.httpHeaderFields;
        TorrentStream::instance().startAsync(playUrl, stream.fileIdx, [this, headers](bool ok, const std::string& err) {
            if (ok) {
                printf("[App] Torrent metadata resolved, queuing playback on main thread!\n");
                std::lock_guard<std::mutex> lock(m_torrentMutex);
                m_pendingTorrentPlay = true;
                m_pendingTorrentHeaders = headers;
                m_torrentFailed = false;
                m_torrentErrorMsg.clear();
            } else {
                printf("[App] Torrent start failed or cancelled: %s\n", err.c_str());
                std::lock_guard<std::mutex> lock(m_torrentMutex);
                m_torrentFailed = true;
                m_torrentErrorMsg = err.empty() ? "No seeders or peers available online" : err;
                m_torrentBuffering = false;
            }
        });
        return;
    }

    printf("Playing stream URL: %s\n", playUrl.c_str());

    m_player.play(playUrl, stream.httpHeaderFields, stream.audioUrl);
    m_screen = Screen::PLAYER;
    m_osdShowTime = SDL_GetTicks();
}

bool App::openSwkbd(std::string& output, const std::string& header, const std::string& initialText) {
#ifdef __SWITCH__
    SwkbdConfig kbd;
    swkbdCreate(&kbd, 0);
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetStringLenMax(&kbd, 1024);
    if (!header.empty()) {
        swkbdConfigSetHeaderText(&kbd, header.c_str());
    }
    if (!initialText.empty()) {
        swkbdConfigSetInitialText(&kbd, initialText.c_str());
    }
    char buf[1024] = {0};
    Result rc = swkbdShow(&kbd, buf, sizeof(buf));
    swkbdClose(&kbd);
    if (R_SUCCEEDED(rc)) {
        output = buf;
        return true;
    }
    return false;
#else
    printf("\n--- INPUT REQUIRED ---\n");
    if (!header.empty()) {
        printf("%s\n", header.c_str());
    }
    if (!initialText.empty()) {
        printf("Default: %s\n", initialText.c_str());
    }
    printf("Enter text: ");
    fflush(stdout);

    char buf[1024] = {0};
    if (fgets(buf, sizeof(buf), stdin)) {
        std::string str(buf);
        while (!str.empty() && (str.back() == '\n' || str.back() == '\r')) {
            str.pop_back();
        }
        if (str.empty() && !initialText.empty()) {
            output = initialText;
        } else {
            output = str;
        }
        return true;
    }
    return false;
#endif
}

void App::shutdown() {
    // Guard to prevent double-shutdown
    if (!m_window) return;

    // 0. Cancel all in-flight HTTP requests so blocked threads return quickly
    m_http.cancel();
    m_homeHttp.cancel();
    m_imageHttp.cancel();

    // Signal sleeping threads (torrent poller) to wake up immediately
    m_shuttingDown = true;
    m_shutdownCv.notify_all();

    // 1. Terminate and join all background threads
    m_downloadWorkerRunning = false;
    m_downloadQueueCV.notify_all();
    for (auto& t : m_downloadWorkers) {
        if (t.joinable()) {
            t.join();
        }
    }
    m_downloadWorkers.clear();

    {
        std::lock_guard<std::mutex> lock(m_torrentMutex);
        m_torrentPollingActive = false;
    }
    if (m_torrentPollingThread.joinable()) {
        m_torrentPollingThread.join();
    }
    if (m_homeLoadingThread.joinable()) {
        m_homeLoadingThread.join(); // returns fast: curl aborted
    }
    for (auto& task : m_tasks) {
        if (task.thread.joinable()) task.thread.join(); // returns fast: curl aborted
    }
    m_tasks.clear();
    m_workerRunning = false;
    m_workerCv.notify_all();
    if (m_detailWorkerThread.joinable()) {
        m_detailWorkerThread.join(); // returns fast: curl aborted
    }
    if (m_installThread.joinable()) {
        m_installThread.join(); // returns fast: curl aborted
    }
    if (m_subSearchThread.joinable()) {
        m_subSearchThread.join();
    }

    // 2. Save configurations
    m_library.save(LIB_FILE);
    m_addonManager.saveConfig(CONFIG_FILE);

    // 3. Clean up input controllers
    if (m_gameController) {
        SDL_GameControllerClose(m_gameController);
        m_gameController = nullptr;
    }

    // 4. Stop mpv playback before destroying it so it drains buffers fast
    m_player.stop();
    m_player.shutdown();

    // Auto-clear catalog poster cache on every app exit
    cleanCatalogImageCache();

    delete m_imageCache;
    m_imageCache = nullptr;

    if (m_fontLarge)  { TTF_CloseFont(m_fontLarge);  m_fontLarge  = nullptr; }
    if (m_fontNormal) { TTF_CloseFont(m_fontNormal); m_fontNormal = nullptr; }
    if (m_fontSmall)  { TTF_CloseFont(m_fontSmall);  m_fontSmall  = nullptr; }
    
    clearTextCache();
    if (m_fontBold)   { TTF_CloseFont(m_fontBold);   m_fontBold   = nullptr; }
    if (m_fontTitle)  { TTF_CloseFont(m_fontTitle);  m_fontTitle  = nullptr; }
    if (m_iconTexture) { SDL_DestroyTexture(m_iconTexture); m_iconTexture = nullptr; }
    if (m_pillTexture) { SDL_DestroyTexture(m_pillTexture); m_pillTexture = nullptr; }
    if (m_renderer) { SDL_DestroyRenderer(m_renderer); m_renderer = nullptr; }
    if (m_window)   { SDL_DestroyWindow(m_window);     m_window   = nullptr; }
    
    IMG_Quit();
    TTF_Quit();
    SDL_Quit();

#ifdef __SWITCH__
    lblExit();
#endif
}

void App::handleDrag(int dx, int dy) {
    if (dx == 0 && dy == 0) return;
    printf("[Touch] handleDrag: dx=%d, dy=%d, accumX=%d, accumY=%d, screen=%d\n", 
           dx, dy, m_dragAccumX, m_dragAccumY, (int)m_screen);

    switch (m_screen) {
    case Screen::PLAYER: {
        if (m_showSubList) {
            m_dragAccumY += dy;
            if (abs(m_dragAccumY) >= 30) {
                int diff = -m_dragAccumY / 30;
                m_dragAccumY = 0;
                if (m_subAddonMode) {
                    std::lock_guard<std::mutex> lock(m_subMutex);
                    if (!m_addonSubtitles.empty()) {
                        m_subAddonIndex = std::clamp(m_subAddonIndex + diff, 0, (int)m_addonSubtitles.size() - 1);
                    }
                } else {
                    auto tracks = m_player.getSubtitleTracks();
                    int totalItems = 1 + (int)tracks.size();
                    m_subListIndex = std::clamp(m_subListIndex + diff, 0, totalItems - 1);
                }
            }
        } else if (m_showAudioList) {
            m_dragAccumY += dy;
            if (abs(m_dragAccumY) >= 30) {
                int diff = -m_dragAccumY / 30;
                m_dragAccumY = 0;
                auto tracks = m_player.getAudioTracks();
                if (!tracks.empty()) {
                    m_audioListIndex = std::clamp(m_audioListIndex + diff, 0, (int)tracks.size() - 1);
                }
            }
        } else {
            // Determine player gesture on first drag motion if not already locked
            if (m_playerTouchGesture == 0) {
                if (m_touchStartX < 440) {
                    m_playerTouchGesture = 1; // Left side: Brightness
                    printf("[Player] Touch gesture locked: BRIGHTNESS (startX=%d)\n", m_touchStartX);
                } else if (m_touchStartX > 840) {
                    m_playerTouchGesture = 2; // Right side: Volume
                    printf("[Player] Touch gesture locked: VOLUME (startX=%d)\n", m_touchStartX);
                } else {
                    m_playerTouchGesture = 3; // Center / horizontal: Scrub
                    printf("[Player] Touch gesture locked: SCRUB (startX=%d)\n", m_touchStartX);
                }
            }

            if (m_playerTouchGesture == 1) {
                // Swipe up / down on left side: adjust brightness
                float deltaBrt = -dy / 300.0f;
                m_brightness = std::clamp(m_brightness + deltaBrt, 0.05f, 1.0f);
#ifdef __SWITCH__
                lblSetCurrentBrightnessSetting(m_brightness);
#endif
                m_brightnessShowTime = SDL_GetTicks();
            } else if (m_playerTouchGesture == 2) {
                // Swipe up / down on right side: adjust volume
                double deltaVol = -dy / 3.0; // 300px drag = 100% volume
                m_player.changeVolume(deltaVol);
                m_volumeShowTime = SDL_GetTicks();
            } else {
                // Center / Horizontal drag: Swipe to scrub
                if (!m_isScrubbing) {
                    m_isScrubbing = true;
                    m_scrubStartPos = m_player.getPosition();
                    m_scrubCurrentPos = m_scrubStartPos;
                    printf("[Touch] Drag Player: Scrubbing started at pos=%.2f\n", m_scrubStartPos);
                }
                
                m_dragAccumX += dx;
                double duration = m_player.getDuration();
                if (duration > 0.0) {
                    m_scrubCurrentPos = m_scrubStartPos + m_dragAccumX * 0.25;
                    if (m_scrubCurrentPos < 0.0) m_scrubCurrentPos = 0.0;
                    if (m_scrubCurrentPos > duration) m_scrubCurrentPos = duration;
                    m_osdShowTime = SDL_GetTicks(); // Keep OSD showing
                }
            }
        }
        break;
    }

    default:
        scrollBy(dx, dy);
        break;
    }
}

void App::handleLongPress(int x, int y) {
    if (m_screen != Screen::PLAYER) activateHit(x, y, true);
}

void App::triggerSkipIndicator(double deltaSec) {
    uint32_t now = SDL_GetTicks();
    if (now - m_skipShowTime < 1100 && ((deltaSec > 0 && m_skipDelta > 0) || (deltaSec < 0 && m_skipDelta < 0))) {
        m_skipDelta += deltaSec;
    } else {
        m_skipDelta = deltaSec;
    }
    m_skipShowTime = now;
    printf("[Player] Skip Indicator triggered: delta=%.1fs, totalAccum=%.1fs\n", deltaSec, m_skipDelta);
}

} // namespace ss
