// SwitchStream — YouTube section
#include "../app.h"
#include "../net/youtube.h"
#include "common.h"
#include <algorithm>
#include <fstream>

namespace ss {

static const char* const SORTS[] = {"relevance", "date", "views", "rating"};
static const char* const DATES[] = {"", "today", "week", "month", "year"};
static const char* const DURATIONS[] = {"", "short", "medium", "long"};

void App::drawVideoCard(const MetaItem& item, int x, int y, int w, bool selected) {
    const int h = w * 9 / 16;
    if (item.id.rfind(youtube::CHANNEL_PREFIX, 0) == 0) {
        const int d = h - 24, ax = x + (w - d) / 2, ay = y + 12;
        fillRound(x, y, w, h, 10, {255, 255, 255, 18});
        if (SDL_Texture* tex = image(item.poster, 176)) fillRound(ax, ay, d, d, d / 2.0f, {255, 255, 255, 255}, tex);
        else {
            fillRound(ax, ay, d, d, d / 2.0f, SURFACE_HI);
            drawIcon(Icon::YOUTUBE, x + w / 2, y + h / 2, 44, {255, 255, 255, 90});
        }
        if (followsChannel(item.channelId)) {
            fillRound(x + w - 34, y + 10, 24, 24, 12, PURPLE);
            drawIcon(Icon::CHECK, x + w - 22, y + 22, 16, TEXT_PRIMARY);
        }
        if (selected) strokeRound(x - 3, y - 3, w + 6, h + 6, 13, 3, TEXT_PRIMARY);
        drawTextFit(item.name, x + w / 2, y + h + 8, w - 4, selected ? TEXT_PRIMARY : TEXT_SECONDARY, m_fontSmall, true);
        drawTextFit(item.description, x + w / 2, y + h + 30, w - 4, TEXT_FAINT, m_fontSmall, true);
        return;
    }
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

// ─── Followed channels ───────────────────────

// One channel per line: id, name, picture and subscriber text separated by tabs
void App::loadChannels() {
    std::ifstream in(CHANNEL_FILE);
    std::string line;
    while (std::getline(in, line)) {
        std::vector<std::string> f(1);
        for (char c : line) {
            if (c == '\t') f.emplace_back();
            else if (c != '\r') f.back() += c;
        }
        f.resize(4);
        if (f[0].empty() || f[1].empty() || followsChannel(f[0])) continue;
        MetaItem m;
        m.id = youtube::CHANNEL_PREFIX + f[0];
        m.type = "youtube";
        m.channelId = f[0];
        m.name = m.channelName = f[1];
        m.poster = f[2];
        m.description = f[3];
        m_ytChannels.push_back(std::move(m));
    }
    m_yt.view = m_ytChannels.empty() ? YouTubeView::POPULAR : YouTubeView::CHANNELS;
}

void App::saveChannels() {
    std::ofstream out(CHANNEL_FILE, std::ios::trunc);
    for (const auto& c : m_ytChannels) {
        std::string name = c.name;
        std::replace(name.begin(), name.end(), '\t', ' ');
        std::replace(name.begin(), name.end(), '\n', ' ');
        out << c.channelId << '\t' << name << '\t' << c.poster << '\t' << c.description << '\n';
    }
    out.flush();
    if (!out) toast("Could not save your channels to the SD card", true);
}

bool App::followsChannel(const std::string& channelId) const {
    for (const auto& c : m_ytChannels) if (c.channelId == channelId) return true;
    return false;
}

// `item` is a channel, or a video of the channel
void App::toggleFollow(const MetaItem& item) {
    if (item.channelId.empty()) return;
    MetaItem channel;
    channel.channelId = item.channelId;
    channel.id = youtube::CHANNEL_PREFIX + item.channelId;
    channel.type = "youtube";
    channel.name = channel.channelName = item.channelName;
    if (item.id == channel.id) {
        channel.poster = item.poster;
        channel.description = item.description;
    }
    const bool follow = !followsChannel(channel.channelId);
    if (follow) {
        m_ytChannels.push_back(channel);
        std::sort(m_ytChannels.begin(), m_ytChannels.end(),
                  [](const MetaItem& a, const MetaItem& b) { return lowerCase(a.name) < lowerCase(b.name); });
    } else {
        m_ytChannels.erase(std::remove_if(m_ytChannels.begin(), m_ytChannels.end(),
                                          [&](const MetaItem& c) { return c.channelId == channel.channelId; }),
                           m_ytChannels.end());
    }
    // Lists of followed channels, open or waiting behind a channel page, are out of date now
    if (m_yt.view == YouTubeView::CHANNELS) m_yt.items = m_ytChannels;
    for (auto& back : m_ytBack) {
        if (back.view == YouTubeView::CHANNELS || back.view == YouTubeView::FEED) back.started = false;
    }
    toast((follow ? "Following " : "Unfollowed ") + channel.name);
    saveChannels();

    const std::string server = m_addonManager.getYouTubeServer();
    if (follow && channel.poster.empty() && !server.empty()) {
        // Followed from a video, which doesn't carry the channel's picture
        runTask([this, server, id = channel.channelId]() {
            MetaItem info;
            std::string error;
            if (!youtube::channel(m_http, server, id, info, error)) return;
            std::lock_guard<std::mutex> lock(m_ytMutex);
            m_ytChannelInfo.push_back(std::move(info));
        });
    }
}

void App::openChannel(const MetaItem& source) {
    if (source.channelId.empty()) {
        toast("The server didn't say which channel this video is from", true);
        return;
    }
    const MetaItem item = source; // may live in the list replaced below
    if (m_yt.view == YouTubeView::CHANNEL && m_yt.channel.channelId == item.channelId) return;
    if (m_ytLoading) m_yt.started = !m_yt.items.empty(); // its answer will be dropped: load again on return
    m_ytBack.push_back(std::move(m_yt));
    m_yt = YouTubeList();
    m_yt.view = YouTubeView::CHANNEL;
    m_yt.channel = item;
    goTo(Screen::YOUTUBE);
    loadYouTube(false);
}

bool App::leaveChannel() {
    if (m_yt.view != YouTubeView::CHANNEL) return false;
    ++m_ytListGen;
    m_ytLoading = false;
    if (m_ytBack.empty()) {
        showYouTube(YouTubeView::CHANNELS);
        return true;
    }
    m_yt = std::move(m_ytBack.back());
    m_ytBack.pop_back();
    m_scroll.reset();
    m_zone = Zone::CONTENT;
    return true;
}

// The - button: from a video to its channel, and on a channel page follow or unfollow it
void App::youTubeMinus() {
    if (m_yt.view == YouTubeView::CHANNEL) toggleFollow(m_yt.channel);
    else if (m_yt.index < (int)m_yt.items.size()) openChannel(m_yt.items[m_yt.index]);
}

// ─── Lists ───────────────────────────────────

void App::showYouTube(YouTubeView view) {
    m_ytBack.clear();
    m_yt = YouTubeList();
    m_yt.view = view;
    loadYouTube(false);
}

void App::resetYouTube() {
    ++m_ytListGen;
    m_ytLoading = false;
    m_ytBack.clear();
    m_yt = YouTubeList();
    m_yt.view = m_ytChannels.empty() ? YouTubeView::POPULAR : YouTubeView::CHANNELS; // loads on the next frame
}

void App::loadYouTube(bool nextPage) {
    const std::string server = m_addonManager.getYouTubeServer();
    if (server.empty()) return;
    if (!nextPage) {
        m_yt.items.clear();
        m_yt.next.clear();
        m_yt.index = m_yt.page = 0;
        m_yt.end = false;
        m_scroll.reset();
    }
    m_yt.error.clear();
    m_yt.started = true;
    const int gen = ++m_ytListGen;
    m_ytLoading = false;

    if (m_yt.view == YouTubeView::CHANNELS || (m_yt.view == YouTubeView::FEED && m_ytChannels.empty())) {
        if (m_yt.view == YouTubeView::CHANNELS) m_yt.items = m_ytChannels;
        m_yt.end = true;
        return;
    }
    m_ytLoading = true;
    if (m_yt.view == YouTubeView::FEED) {
        std::vector<std::string> ids;
        for (const auto& c : m_ytChannels) ids.push_back(c.channelId);
        runTask([this, server, ids, gen]() {
            YouTubePage page;
            page.gen = gen;
            youtube::feed(m_http, server, ids, page.items, page.error);
            std::lock_guard<std::mutex> lock(m_ytMutex);
            m_ytPages.push_back(std::move(page));
        });
        return;
    }

    youtube::Query query;
    query.page = m_yt.page + 1;
    if (m_yt.view == YouTubeView::CHANNEL) {
        query.channel = m_yt.channel.channelId;
        query.next = m_yt.next;
        query.sort = m_ytChannelSort ? "popular" : "newest";
    } else if (m_yt.view == YouTubeView::SEARCH) {
        query.text = m_yt.query;
        query.channels = m_ytKind == 1;
        if (!query.channels) {
            query.sort = SORTS[m_ytSort];
            query.date = DATES[m_ytDate];
            query.duration = DURATIONS[m_ytDuration];
        }
    }
    runTask([this, server, query, gen]() {
        YouTubePage page;
        page.gen = gen;
        youtube::list(m_http, server, query, page.items, page.error, &page.next);
        std::lock_guard<std::mutex> lock(m_ytMutex);
        m_ytPages.push_back(std::move(page));
    });
}

void App::searchYouTube(const std::string& query) {
    const std::string text = query; // may be an element of the history
    goTo(Screen::YOUTUBE);
    rememberQuery(YOUTUBE_FILE, m_ytHistory, text);
    m_ytBack.clear();
    m_yt = YouTubeList();
    m_yt.view = YouTubeView::SEARCH;
    m_yt.query = text;
    loadYouTube(false);
}

void App::promptYouTube() {
    if (m_addonManager.getYouTubeServer().empty()) return promptYouTubeServer();
    std::string text;
    if (!openSwkbd(text, "Search YouTube or enter a video link", m_yt.query)) return;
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
    resetYouTube();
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
    std::vector<MetaItem> info;
    std::unique_ptr<youtube::Playback> opened;
    std::string openError;
    {
        std::lock_guard<std::mutex> lock(m_ytMutex);
        pages.swap(m_ytPages);
        info.swap(m_ytChannelInfo);
        opened = std::move(m_ytOpened);
        openError = m_ytOpenError;
    }
    for (const auto& found : info) {
        for (auto* channels : {&m_ytChannels, &m_yt.items}) {
            for (auto& c : *channels) {
                if (c.id != found.id) continue;
                c.poster = found.poster;
                c.description = found.description;
            }
        }
    }
    if (!info.empty()) saveChannels();
    for (auto& page : pages) {
        if (page.gen != m_ytListGen) continue;
        m_ytLoading = false;
        m_yt.error = page.error;
        if (!page.error.empty()) continue;
        m_yt.page++;
        const size_t before = m_yt.items.size();
        for (auto& item : page.items) {
            bool known = false;
            for (const auto& have : m_yt.items) known = known || have.id == item.id;
            if (!known) m_yt.items.push_back(std::move(item));
        }
        const bool repeated = page.next == m_yt.next;
        m_yt.next = page.next;
        // Popular videos and the feed are one page; channels say when there is more; searches run until nothing new comes
        m_yt.end = m_yt.items.size() == before || m_yt.view == YouTubeView::POPULAR || m_yt.view == YouTubeView::FEED ||
                   (m_yt.view == YouTubeView::CHANNEL && (page.next.empty() || repeated));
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
    if (!m_yt.started) loadYouTube(false);

    Filter browse;
    browse.label = "Browse";
    browse.options = {"My channels", "New videos", "Popular"};
    browse.selected = (int)m_yt.view < 3 ? (int)m_yt.view : -1;
    browse.onSelect = [this](int i) { showYouTube((YouTubeView)i); };
    m_filters.push_back(std::move(browse));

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
    if (m_yt.view == YouTubeView::CHANNEL) {
        const bool following = followsChannel(m_yt.channel.channelId);
        Filter follow;
        follow.label = following ? "Following" : "Follow";
        follow.icon = following ? Icon::CHECK : Icon::PLUS;
        follow.action = [this]() { toggleFollow(m_yt.channel); };
        m_filters.push_back(std::move(follow));
        choice({"Newest first", "Most popular"}, m_ytChannelSort);
        const std::string& name = m_yt.channel.channelName;
        const int w = std::min(520, textWidth(name, m_fontBold));
        drawTextFit(name, CONTENT_R - 44 - w, FILTER_Y + 8, 520, TEXT_PRIMARY, m_fontBold);
    } else {
        if (m_yt.view == YouTubeView::SEARCH) {
            choice({"Videos", "Channels"}, m_ytKind);
            if (m_ytKind == 0) {
                choice({"Most relevant", "Newest first", "Most viewed", "Best rated"}, m_ytSort);
                choice({"Any time", "Today", "This week", "This month", "This year"}, m_ytDate);
                choice({"Any length", "Under 4 min", "4 to 20 min", "Over 20 min"}, m_ytDuration);
            }
        }
        if (!m_ytHistory.empty()) {
            Filter recent;
            recent.label = "Recent searches";
            recent.options = m_ytHistory;
            recent.selected = -1;
            recent.onSelect = [this](int i) {
                if (i < (int)m_ytHistory.size()) searchYouTube(m_ytHistory[i]);
            };
            m_filters.push_back(std::move(recent));
        }
        if (m_yt.view != YouTubeView::SEARCH) serverButton();
    }

    if (m_yt.items.empty()) {
        const bool mine = m_yt.view == YouTubeView::CHANNELS || m_yt.view == YouTubeView::FEED;
        if (m_ytLoading) drawSpinner((NAV_W + SCREEN_W) / 2, 340, 26);
        else if (!m_yt.error.empty()) renderEmpty(Icon::YOUTUBE, "YouTube is not available", m_yt.error + ". Press A to retry.");
        else if (mine && m_ytChannels.empty()) renderEmpty(Icon::YOUTUBE, "You don't follow any channels yet", "Press Y to search, pick Channels in the filters, then press X on a channel to follow it.");
        else if (m_yt.view == YouTubeView::SEARCH) renderEmpty(Icon::YOUTUBE, "No results for \"" + m_yt.query + "\"", "Try other words or fewer filters.");
        else renderEmpty(Icon::YOUTUBE, "No videos here", "Press Y to type a search or a video link.");
        return;
    }
    renderGrid(m_yt.items, m_yt.index, CONTENT_X - 8, CONTENT_Y, CONTENT_R - CONTENT_X + 8, CONTENT_B - CONTENT_Y, 4, 268,
               [this](int i) { if (i < (int)m_yt.items.size()) openItem(MetaItem(m_yt.items[i]), "", "YouTube"); }, true);

    const bool nearEnd = m_yt.index + 8 >= (int)m_yt.items.size() || m_scroll.pos > m_scroll.maxPos - 300;
    if (nearEnd && !m_ytLoading && !m_yt.end && m_yt.error.empty()) loadYouTube(true);
    if (m_ytLoading) drawSpinner(CONTENT_R - 14, FILTER_Y + 20, 12);
}

} // namespace ss
