// SwitchStream — YouTube section
#include "../app.h"
#include "../net/youtube.h"
#include "common.h"
#include <algorithm>

namespace ss {

static const char* const SORTS[] = {"relevance", "date", "views", "rating"};
static const char* const DATES[] = {"", "today", "week", "month", "year"};
static const char* const DURATIONS[] = {"", "short", "medium", "long"};

void App::drawVideoCard(const MetaItem& item, int x, int y, int w, bool selected) {
    const int h = w * 9 / 16;
    fillRound(x, y, w, h, 10, {255, 255, 255, 18});
    int tw = 0, th = 0;
    SDL_Texture* tex = image(item.poster, 360);
    if (tex) SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
    if (tw > 0 && th > 0) {
        SDL_FRect uv = {0, 0, 1, 1};
        const float aspect = (float)tw / th;
        if (aspect < 16 / 9.0f) { // 4:3 thumbnails carry black bars
            uv.h = aspect * 9 / 16;
            uv.y = (1 - uv.h) / 2;
        }
        fillRound(x, y, w, h, 10, {255, 255, 255, 255}, tex, &uv);
    } else {
        drawIcon(Icon::YOUTUBE, x + w / 2, y + h / 2, 44, {255, 255, 255, 60});
    }
    if (!item.runtime.empty()) {
        const int bw = textWidth(item.runtime, m_fontSmall) + 14;
        fillRound(x + w - bw - 8, y + h - 34, bw, 24, 6, item.runtime == "LIVE" ? RED : SDL_Color{0, 0, 0, 200});
        drawText(item.runtime, x + w - bw - 1, y + h - 32, TEXT_PRIMARY, m_fontSmall);
    }
    const LibraryItem* saved = m_library.getItem(item.id);
    if (saved && saved->progress > 0.01) {
        fillRound(x + 6, y + h - 7, w - 12, 4, 2, {0, 0, 0, 170});
        fillRound(x + 6, y + h - 7, std::max(4.0f, (w - 12) * (float)saved->progress), 4, 2, PURPLE);
    }
    if (selected) strokeRound(x - 3, y - 3, w + 6, h + 6, 13, 3, TEXT_PRIMARY);
    drawTextFit(item.name, x + 2, y + h + 8, w - 4, selected ? TEXT_PRIMARY : TEXT_SECONDARY, m_fontSmall);
    drawTextFit(item.description, x + 2, y + h + 30, w - 4, TEXT_FAINT, m_fontSmall);
}

void App::loadYouTube(bool nextPage) {
    const std::string server = m_addonManager.getYouTubeServer();
    if (server.empty()) return;
    if (!nextPage) {
        m_ytItems.clear();
        m_ytIndex = 0;
        m_ytPage = 0;
        m_ytEnd = false;
        m_scroll.reset();
    }
    m_ytError.clear();
    m_ytLoading = true;
    m_ytStarted = true;

    youtube::Query query;
    query.text = m_ytQuery;
    query.page = m_ytPage + 1;
    if (!query.text.empty()) {
        query.sort = SORTS[m_ytSort];
        query.date = DATES[m_ytDate];
        query.duration = DURATIONS[m_ytDuration];
    }
    const int gen = ++m_ytListGen;
    runTask([this, server, query, gen]() {
        YouTubePage page;
        page.gen = gen;
        youtube::list(m_http, server, query, page.items, page.error);
        std::lock_guard<std::mutex> lock(m_ytMutex);
        if (gen == m_ytListGen) m_ytPages.push_back(std::move(page));
    });
}

void App::searchYouTube(const std::string& query) {
    goTo(Screen::YOUTUBE);
    m_ytQuery = query;
    if (!query.empty()) rememberQuery(YOUTUBE_FILE, m_ytHistory, query);
    loadYouTube(false);
}

void App::promptYouTube() {
    if (m_addonManager.getYouTubeServer().empty()) return promptYouTubeServer();
    std::string text;
    if (!openSwkbd(text, "Search YouTube or enter a video link", m_ytQuery)) return;
    const size_t begin = text.find_first_not_of(" \t"), end = text.find_last_not_of(" \t");
    if (begin == std::string::npos) return;
    text = text.substr(begin, end - begin + 1);
    const std::string id = youtube::videoIdFromUrl(text);
    if (id.empty()) return searchYouTube(text);
    MetaItem item;
    item.id = youtube::ID_PREFIX + id;
    item.type = "youtube";
    openYouTube(id, &item);
}

void App::promptYouTubeServer() {
    std::string text;
    if (!openSwkbd(text, "Invidious server (e.g. 192.168.1.20:3000)", m_addonManager.getYouTubeServer())) return;
    m_addonManager.setYouTubeServer(youtube::normalizeServer(text));
    m_addonManager.saveConfig(CONFIG_FILE);
    m_ytItems.clear();
    m_ytError.clear();
    m_ytStarted = false; // the screen loads again on its next frame
}

// Looks up the playable links, then plays. `item` is null for a YouTube stream of another title.
void App::openYouTube(const std::string& videoId, const MetaItem* item) {
    if (m_ytOpening) return;
    const std::string server = m_addonManager.getYouTubeServer();
    if (server.empty()) {
        toast("Set a YouTube server in the YouTube section first", true);
        return;
    }
    m_ytOpening = true;
    m_ytOpenOwnsMeta = item != nullptr;
    if (item) {
        m_ytOpenItem = *item;
        m_ytReturn = m_screen;
    }
    const int gen = ++m_ytOpenGen;
    runTask([this, server, videoId, gen]() {
        auto playback = std::make_unique<youtube::Playback>();
        std::string error;
        youtube::open(m_http, server, videoId, *playback, error);
        std::lock_guard<std::mutex> lock(m_ytMutex);
        if (gen != m_ytOpenGen) return; // cancelled
        m_ytOpened = std::move(playback);
        m_ytOpenError = error;
    });
}

void App::cancelYouTube() {
    ++m_ytOpenGen;
    m_ytOpening = false;
    std::lock_guard<std::mutex> lock(m_ytMutex);
    m_ytOpened.reset();
}

// Main thread, once per frame: picks up what the background jobs finished
void App::updateYouTube() {
    std::vector<YouTubePage> pages;
    std::unique_ptr<youtube::Playback> opened;
    std::string openError;
    {
        std::lock_guard<std::mutex> lock(m_ytMutex);
        pages.swap(m_ytPages);
        opened = std::move(m_ytOpened);
        openError = m_ytOpenError;
    }
    for (auto& page : pages) {
        if (page.gen != m_ytListGen) continue;
        m_ytLoading = false;
        m_ytError = page.error;
        if (!page.error.empty()) continue;
        m_ytPage++;
        const size_t before = m_ytItems.size();
        for (auto& item : page.items) {
            bool known = false;
            for (const auto& have : m_ytItems) known = known || have.id == item.id;
            if (!known) m_ytItems.push_back(std::move(item));
        }
        m_ytEnd = m_ytQuery.empty() || m_ytItems.size() == before; // the popular list has one page
    }

    if (!opened || !m_ytOpening) return;
    m_ytOpening = false;
    if (opened->streams.empty()) {
        toast(openError, true);
        return;
    }
    if (m_ytOpenOwnsMeta) {
        MetaItem meta = opened->meta.id.empty() ? m_ytOpenItem : opened->meta;
        if (!m_ytOpenItem.name.empty()) meta.name = m_ytOpenItem.name;
        if (!m_ytOpenItem.poster.empty()) meta.poster = m_ytOpenItem.poster;
        std::lock_guard<std::mutex> lock(m_streamsMutex);
        ++m_detailGeneration; // drop answers still on their way for the previous title
        m_detailMeta = std::move(meta);
        m_detailEpisodes.clear();
        m_detailSeasons.clear();
        m_detailStreams = opened->streams; // the player's quality list
        m_detailStreamIndex = 0;
        m_currentPlayingEpisodeId.clear();
    }
    playStream(opened->streams[0]);
}

void App::renderYouTube() {
    auto serverButton = [this]() {
        Filter server;
        server.label = "Server";
        server.icon = Icon::SETTINGS;
        server.action = [this]() { promptYouTubeServer(); };
        m_filters.push_back(std::move(server));
    };
    if (m_addonManager.getYouTubeServer().empty()) {
        serverButton();
        renderEmpty(Icon::YOUTUBE, "Connect a YouTube server", "Press Y and enter the address of an Invidious server. See the README for how to run one.");
        return;
    }
    if (!m_ytStarted) loadYouTube(false);

    if (!m_ytQuery.empty()) {
        auto choice = [this](std::vector<std::string> options, int& value) {
            Filter f;
            f.options = std::move(options);
            f.selected = value;
            f.onSelect = [this, &value](int i) {
                value = i;
                loadYouTube(false);
            };
            m_filters.push_back(std::move(f));
        };
        choice({"Most relevant", "Newest first", "Most viewed", "Best rated"}, m_ytSort);
        choice({"Any time", "Today", "This week", "This month", "This year"}, m_ytDate);
        choice({"Any length", "Under 4 min", "4 to 20 min", "Over 20 min"}, m_ytDuration);
    }
    Filter recent;
    recent.label = "Recent searches";
    recent.options = {"Popular videos"};
    recent.options.insert(recent.options.end(), m_ytHistory.begin(), m_ytHistory.end());
    recent.selected = m_ytQuery.empty() ? 0 : -1;
    recent.onSelect = [this](int i) {
        if (i <= (int)m_ytHistory.size()) searchYouTube(i > 0 ? std::string(m_ytHistory[i - 1]) : "");
    };
    m_filters.push_back(std::move(recent));
    serverButton();

    if (m_ytItems.empty()) {
        if (m_ytLoading) drawSpinner((NAV_W + SCREEN_W) / 2, 340, 26);
        else if (!m_ytError.empty()) renderEmpty(Icon::YOUTUBE, "YouTube is not available", m_ytError + ". Press A to retry.");
        else if (m_ytQuery.empty()) renderEmpty(Icon::YOUTUBE, "Search YouTube", "Press Y to type a search or a video link.");
        else renderEmpty(Icon::YOUTUBE, "No videos for \"" + m_ytQuery + "\"", "Try other words or fewer filters.");
        return;
    }
    renderGrid(m_ytItems, m_ytIndex, CONTENT_X - 8, CONTENT_Y, CONTENT_R - CONTENT_X + 8, CONTENT_B - CONTENT_Y, 4, 268,
               [this](int i) { if (i < (int)m_ytItems.size()) openItem(m_ytItems[i], "", "YouTube"); }, true);

    const bool nearEnd = m_ytIndex + 8 >= (int)m_ytItems.size() || m_scroll.pos > m_scroll.maxPos - 300;
    if (nearEnd && !m_ytLoading && !m_ytEnd && m_ytError.empty()) loadYouTube(true);
    if (m_ytLoading) drawSpinner(CONTENT_R - 14, FILTER_Y + 20, 12);
}

} // namespace ss
