// SwitchStream — Title details: artwork, information, episodes and streams
#include "../app.h"
#include "common.h"
#include <algorithm>

namespace ss {

static constexpr int PANEL_X = 836, PANEL_Y = 28, PANEL_W = 416, PANEL_H = SCREEN_H - 28 - HINT_H - 12;
static constexpr int STREAM_H = 92, EPISODE_H = 84;

// ─── State helpers (call with m_streamsMutex held) ───

std::vector<int> App::visibleStreams() const {
    std::vector<int> out;
    for (int i = 0; i < (int)m_detailStreams.size(); ++i) {
        if (m_detailAddonFilter.empty() || m_detailStreams[i].addonName == m_detailAddonFilter) out.push_back(i);
    }
    return out;
}

std::vector<int> App::seasonEpisodes() const {
    std::vector<int> out;
    const int season = m_detailSeasonFilter < (int)m_detailSeasons.size() ? m_detailSeasons[m_detailSeasonFilter] : -1;
    for (int i = 0; i < (int)m_detailEpisodes.size(); ++i) {
        if (m_detailSeasons.empty() || m_detailEpisodes[i].season == season) out.push_back(i);
    }
    return out;
}

const Video* App::currentEpisode() const {
    for (const auto& ep : m_detailEpisodes) {
        if (ep.id == m_currentPlayingEpisodeId) return &ep;
    }
    return nullptr;
}

// Start on the episode watched last, else on the first regular season
void App::selectInitialEpisode() {
    m_detailEpisodeSelected = true;
    const LibraryItem* saved = m_library.getItem(m_detailMeta.id);
    int season = -1, episode = 0;
    for (const auto& ep : m_detailEpisodes) {
        if (saved && ep.id == saved->videoId) season = ep.season;
    }
    for (size_t i = 0; season < 0 && i < m_detailSeasons.size(); ++i) {
        if (m_detailSeasons[i] > 0) season = m_detailSeasons[i];
    }
    auto it = std::find(m_detailSeasons.begin(), m_detailSeasons.end(), season);
    m_detailSeasonFilter = it == m_detailSeasons.end() ? 0 : (int)(it - m_detailSeasons.begin());
    const auto list = seasonEpisodes();
    for (int i = 0; saved && i < (int)list.size(); ++i) {
        if (m_detailEpisodes[list[i]].id == saved->videoId) episode = i;
    }
    m_detailEpisodeIndex = episode;
    m_panelScroll.reset();
}

// ─── Actions ─────────────────────────────────

void App::leaveDetail() {
    {
        std::lock_guard<std::mutex> lock(m_streamsMutex);
        ++m_detailGeneration; // drop whatever is still loading
        m_loadingDetail = false;
        m_loadingStreams = false;
    }
    m_screen = m_detailReturn;
    m_zone = Zone::CONTENT;
    m_libraryDirty = true;
    m_homeDisplayDirty = true;
}

void App::moveStream(int delta) {
    std::lock_guard<std::mutex> lock(m_streamsMutex);
    const auto list = visibleStreams();
    if (list.empty()) return;
    int at = (int)(std::find(list.begin(), list.end(), m_detailStreamIndex) - list.begin());
    if (at == (int)list.size()) at = 0;
    m_detailStreamIndex = list[std::max(0, std::min((int)list.size() - 1, at + delta))];
}

void App::cycleStreamAddon(int delta) {
    std::lock_guard<std::mutex> lock(m_streamsMutex);
    std::vector<std::string> names = {""};
    for (const auto& s : m_detailStreams) {
        if (std::find(names.begin(), names.end(), s.addonName) == names.end()) names.push_back(s.addonName);
    }
    const int count = (int)names.size();
    int at = (int)(std::find(names.begin(), names.end(), m_detailAddonFilter) - names.begin()) % count;
    m_detailAddonFilter = names[(at + delta + count) % count];
    const auto list = visibleStreams();
    m_detailStreamIndex = list.empty() ? 0 : list[0];
    m_panelScroll.reset();
}

void App::changeSeason(int delta) {
    std::lock_guard<std::mutex> lock(m_streamsMutex);
    const int count = (int)m_detailSeasons.size();
    if (count < 2) return;
    m_detailSeasonFilter = (m_detailSeasonFilter + delta + count) % count;
    m_detailEpisodeIndex = 0;
    m_panelScroll.reset();
}

void App::openEpisode(int seasonIndex) {
    std::string id;
    {
        std::lock_guard<std::mutex> lock(m_streamsMutex);
        const auto list = seasonEpisodes();
        if (seasonIndex < 0 || seasonIndex >= (int)list.size()) return;
        m_detailEpisodeIndex = seasonIndex;
        m_detailFocus = DetailFocus::STREAMS;
        const std::string& wanted = m_detailEpisodes[list[seasonIndex]].id;
        if (wanted != m_currentPlayingEpisodeId || (m_detailStreams.empty() && !m_loadingStreams)) id = wanted;
        m_panelScroll.reset();
    }
    if (id.empty()) return; // its streams are already listed
    m_detailAddonFilter.clear();
    loadEpisodeStreams(id);
}

void App::playSelectedStream() {
    Stream stream;
    {
        std::lock_guard<std::mutex> lock(m_streamsMutex);
        const auto list = visibleStreams();
        if (std::find(list.begin(), list.end(), m_detailStreamIndex) == list.end()) return;
        stream = m_detailStreams[m_detailStreamIndex];
    }
    if (stream.url.empty() && stream.infoHash.empty()) {
        toast("This link only opens in a web browser", true);
        return;
    }
    playStream(stream);
}

void App::toggleAllSources() {
    if (!m_detailFromStreamAndCatalogAddon) return;
    m_detailShowAllAddons = !m_detailShowAllAddons;
    m_detailAddonFilter.clear();
    if (m_detailShowAllAddons) loadAdditionalStreams();
    else filterStreamsToOriginAddon();
}

void App::inputDetail(u64 kDown) {
    bool episodes, hasEpisodes, loading;
    int episodeCount;
    {
        std::lock_guard<std::mutex> lock(m_streamsMutex);
        loading = m_loadingDetail;
        hasEpisodes = !m_detailEpisodes.empty();
        episodes = hasEpisodes && m_detailFocus == DetailFocus::EPISODES;
        episodeCount = (int)seasonEpisodes().size();
    }

    if ((kDown & HidNpadButton_B) || ((kDown & HidNpadButton_Left) && hasEpisodes && !episodes)) {
        if (hasEpisodes && !episodes) {
            std::lock_guard<std::mutex> lock(m_streamsMutex);
            m_detailFocus = DetailFocus::EPISODES;
            m_panelScroll.reset();
        } else {
            leaveDetail();
        }
        return;
    }
    if (kDown & HidNpadButton_X) {
        toggleLibrary(m_detailMeta);
        return;
    }
    if (loading) return;

    if (episodes) {
        if (kDown & HidNpadButton_Up) m_detailEpisodeIndex = std::max(0, m_detailEpisodeIndex - 1);
        else if (kDown & HidNpadButton_Down) m_detailEpisodeIndex = std::min(episodeCount - 1, m_detailEpisodeIndex + 1);
        else if (kDown & HidNpadButton_L) changeSeason(-1);
        else if (kDown & HidNpadButton_R) changeSeason(1);
        else if (kDown & (HidNpadButton_A | HidNpadButton_Right)) openEpisode(m_detailEpisodeIndex);
        return;
    }
    if (kDown & HidNpadButton_Up) moveStream(-1);
    else if (kDown & HidNpadButton_Down) moveStream(1);
    else if (kDown & HidNpadButton_ZL) cycleStreamAddon(-1);
    else if (kDown & HidNpadButton_ZR) cycleStreamAddon(1);
    else if (kDown & HidNpadButton_A) playSelectedStream();
    else if (kDown & HidNpadButton_Y) toggleAllSources();
}

// ─── Rendering ───────────────────────────────

static std::string episodeTitle(const Video& ep, bool collection) {
    if (collection) return ep.title.empty() ? "Movie " + std::to_string(ep.episode) : ep.title;
    if (ep.episode == 0 && ep.id.rfind("yt_id:", 0) == 0) return ep.title; // a channel's upload has no number
    return std::to_string(ep.episode) + ". " + (ep.title.empty() ? "Episode " + std::to_string(ep.episode) : ep.title);
}

void App::renderDetail() {
    // The worker thread replaces all of this while the screen is open
    std::lock_guard<std::mutex> lock(m_streamsMutex);
    if (!m_detailEpisodes.empty() && !m_detailEpisodeSelected) selectInitialEpisode();
    const MetaItem& meta = m_detailMeta;

    if (SDL_Texture* art = image(meta.background, 1280)) {
        int tw = 1, th = 1;
        SDL_QueryTexture(art, nullptr, nullptr, &tw, &th);
        const float scale = std::max((float)SCREEN_W / tw, (float)SCREEN_H / th);
        const int w = (int)(tw * scale), h = (int)(th * scale);
        SDL_Rect dst = {(SCREEN_W - w) / 2, (SCREEN_H - h) / 3, w, h};
        SDL_SetTextureColorMod(art, 255, 255, 255);
        SDL_SetTextureAlphaMod(art, 255);
        SDL_RenderCopy(m_renderer, art, nullptr, &dst);
        const SDL_Color dark = withAlpha(BG_BOTTOM, 238), light = withAlpha(BG_BOTTOM, 120);
        drawGradient(0, 0, SCREEN_W, SCREEN_H, dark, light, light, withAlpha(BG_BOTTOM, 252));
    }

    // Back button, also the touch way out
    fillRound(56, 24, 44, 44, 22, SURFACE_HI);
    drawIcon(Icon::CHEVRON, 77, 46, 26, TEXT_PRIMARY, 90);
    hit(40, 10, 90, 72, [this]() { leaveDetail(); });

    const int x = 56, w = 730;
    int y = 92;
    int lw = 0, lh = 0;
    SDL_Texture* logo = image(meta.logo, 640);
    if (logo) SDL_QueryTexture(logo, nullptr, nullptr, &lw, &lh);
    if (logo && lw > 0 && lh > 0) {
        const float scale = std::min(440.0f / lw, 130.0f / lh);
        SDL_Rect dst = {x, y, (int)(lw * scale), (int)(lh * scale)};
        SDL_SetTextureAlphaMod(logo, 255);
        SDL_RenderCopy(m_renderer, logo, nullptr, &dst);
        y += dst.h + 24;
    } else {
        y += drawTextWrapped(meta.name, x, y, w, TEXT_PRIMARY, m_fontTitle, 2 * TTF_FontLineSkip(m_fontTitle)) + 16;
    }
    if (!meta.runtime.empty() || !meta.releaseInfo.empty() || !meta.imdbRating.empty()) {
        drawMetaLine(meta, x, y, w);
        y += 44;
    }

    auto pills = [&](const char* label, const std::vector<std::string>& values, size_t limit) {
        if (values.empty()) return;
        drawText(label, x, y, TEXT_FAINT, m_fontSmall);
        y += 26;
        int px = x;
        for (size_t i = 0; i < values.size() && i < limit; ++i) {
            const int pw = textWidth(values[i], m_fontSmall) + 28;
            if (px + pw > x + w) break;
            fillRound(px, y, pw, 30, 15, SURFACE_HI);
            drawText(values[i], px + 14, y + 5, TEXT_PRIMARY, m_fontSmall);
            px += pw + 10;
        }
        y += 46;
    };
    const int buttonY = SCREEN_H - HINT_H - 66;
    pills("GENRES", meta.genres, 6);
    pills("CAST", meta.cast, 5);
    if (!meta.description.empty() && buttonY - y > 60) {
        drawText("SUMMARY", x, y, TEXT_FAINT, m_fontSmall);
        y += 26;
        drawTextWrapped(meta.description, x, y, w, TEXT_PRIMARY, m_fontNormal, buttonY - y - 14);
    }

    const LibraryItem* saved = m_library.getItem(meta.id);
    const bool inLibrary = saved && saved->bookmarked;
    const char* label = inLibrary ? "In your library" : "Add to library";
    const int bw = textWidth(label, m_fontNormal) + 76;
    fillRound(x, buttonY, bw, 46, 23, SURFACE_HI);
    drawIcon(inLibrary ? Icon::CHECK : Icon::PLUS, x + 30, buttonY + 23, 24, inLibrary ? GREEN : TEXT_PRIMARY);
    drawText(label, x + 52, buttonY + 11, TEXT_PRIMARY, m_fontNormal);
    hit(x, buttonY, bw, 46, [this]() { toggleLibrary(m_detailMeta); });

    fillRound(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 18, withAlpha(BG_BOTTOM, 190));
    strokeRound(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 18, 1, SURFACE);
    if (m_loadingDetail) {
        drawSpinner(PANEL_X + PANEL_W / 2, PANEL_Y + PANEL_H / 2, 22);
    } else if (!m_detailEpisodes.empty() && m_detailFocus == DetailFocus::EPISODES) {
        renderEpisodePanel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
    } else {
        renderStreamPanel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
    }
}

void App::renderEpisodePanel(int x, int y, int w, int h) {
    const bool collection = m_detailMeta.id.rfind("ctmdb.", 0) == 0 || m_detailMeta.type == "collections";
    const auto list = seasonEpisodes();
    const int season = m_detailSeasonFilter < (int)m_detailSeasons.size() ? m_detailSeasons[m_detailSeasonFilter] : 0;

    std::string title = collection ? "Movies" : m_detailMeta.id.rfind("yt_id:", 0) == 0 ? "Videos" : season == 0 ? "Specials" : "Season " + std::to_string(season);
    drawTextCentered(title, x + w / 2, y + 19, TEXT_PRIMARY, m_fontBold);
    if (m_detailSeasons.size() > 1) {
        for (int side : {-1, 1}) {
            const int cx = side < 0 ? x + 36 : x + w - 36;
            fillRound(cx - 20, y + 11, 40, 40, 20, SURFACE_HI);
            drawIcon(Icon::CHEVRON, cx, y + 31, 24, TEXT_PRIMARY, side < 0 ? 90 : -90);
            hit(cx - 34, y, 68, 62, [this, side]() { changeSeason(side); });
        }
    }

    const int top = y + 62, viewH = h - 72;
    m_panelScroll.reveal((float)m_detailEpisodeIndex * EPISODE_H, (float)(m_detailEpisodeIndex + 1) * EPISODE_H, (float)viewH);
    m_panelScroll.tick((float)list.size() * EPISODE_H, (float)viewH);
    const LibraryItem* saved = m_library.getItem(m_detailMeta.id);

    setClip(x, top, w, viewH);
    for (int i = (int)(m_panelScroll.pos / EPISODE_H); i < (int)list.size(); ++i) {
        const int ry = top + i * EPISODE_H - (int)m_panelScroll.pos;
        if (ry > top + viewH) break;
        const Video& ep = m_detailEpisodes[list[i]];
        const bool selected = i == m_detailEpisodeIndex;
        if (selected) fillRound(x + 8, ry + 2, w - 16, EPISODE_H - 4, 12, SURFACE_HI);

        fillRound(x + 16, ry + 10, 114, 64, 8, SURFACE);
        if (SDL_Texture* thumb = image(ep.thumbnail)) {
            int tw = 1, th = 1;
            SDL_QueryTexture(thumb, nullptr, nullptr, &tw, &th);
            const float aspect = (float)tw / th, box = 114.0f / 64;
            SDL_FRect uv = {0, 0, 1, 1};
            if (aspect > box) {
                uv.w = box / aspect;
                uv.x = (1 - uv.w) / 2;
            } else {
                uv.h = aspect / box;
                uv.y = (1 - uv.h) / 2;
            }
            fillRound(x + 16, ry + 10, 114, 64, 8, {255, 255, 255, 255}, thumb, &uv);
        } else {
            drawIcon(Icon::PLAY, x + 73, ry + 42, 24, {255, 255, 255, 70});
        }
        drawTextWrapped(episodeTitle(ep, collection), x + 142, ry + 10, w - 166, selected ? TEXT_PRIMARY : TEXT_SECONDARY, m_fontSmall,
                        2 * TTF_FontLineSkip(m_fontSmall));
        const bool last = saved && saved->videoId == ep.id && saved->progress > 0;
        drawTextFit(last ? "Last watched" : ep.released.substr(0, 10), x + 142, ry + 54, w - 166, last ? PURPLE : TEXT_FAINT, m_fontSmall);
        hit(x, ry, w, EPISODE_H, [this, i]() { openEpisode(i); });
    }
    clearClip();
    drawScrollbar(m_panelScroll, x + w - 8, top, viewH);
}

void App::renderStreamPanel(int x, int y, int w, int h) {
    int top = y + 16;
    const Video* ep = currentEpisode();
    if (!m_detailEpisodes.empty()) {
        // Header leading back to the episode list
        fillRound(x + 16, top - 2, 36, 36, 18, SURFACE_HI);
        drawIcon(Icon::CHEVRON, x + 33, top + 16, 22, TEXT_PRIMARY, 90);
        std::string title = "Streams";
        if (ep) title = (ep->season > 0 ? "S" + std::to_string(ep->season) + "E" + std::to_string(ep->episode) + "  " : "") + ep->title;
        drawTextFit(title, x + 64, top + 3, w - 80, TEXT_PRIMARY, m_fontBold);
        hit(x, y, w, 56, [this]() {
            std::lock_guard<std::mutex> lock(m_streamsMutex);
            m_detailFocus = DetailFocus::EPISODES;
            m_panelScroll.reset();
        });
        top += 48;
    }

    // Addon filter
    std::string filter = m_detailAddonFilter.empty() ? "All addons" : m_detailAddonFilter;
    int pillW = w - 32;
    if (m_detailFromStreamAndCatalogAddon) {
        pillW = w - 32 - 160;
        fillRound(x + w - 166, top, 150, 38, 19, m_detailShowAllAddons ? PURPLE : SURFACE_HI);
        drawTextCentered("All sources", x + w - 91, top + 9, TEXT_PRIMARY, m_fontSmall);
        hit(x + w - 166, top - 4, 150, 46, [this]() { toggleAllSources(); });
    }
    fillRound(x + 16, top, pillW, 38, 19, SURFACE_HI);
    drawTextFit(filter, x + 34, top + 7, pillW - 60, TEXT_PRIMARY, m_fontNormal);
    drawIcon(Icon::CHEVRON, x + pillW - 6, top + 19, 20, TEXT_PRIMARY, -90);
    hit(x + 16, top - 4, pillW, 46, [this]() { cycleStreamAddon(1); });
    top += 50;

    const auto list = visibleStreams();
    const int viewH = y + h - top - 10;
    if (list.empty()) {
        if (m_loadingStreams) {
            drawSpinner(x + w / 2, top + viewH / 2 - 20, 20);
            drawTextCentered("Finding streams...", x + w / 2, top + viewH / 2 + 24, TEXT_SECONDARY, m_fontNormal);
        } else {
            drawTextCentered("No streams found", x + w / 2, top + viewH / 2 - 40, TEXT_PRIMARY, m_fontBold);
            drawTextWrapped("Enable or install more stream addons in Addons to get results for this title.", x + 40, top + viewH / 2, w - 80,
                            TEXT_SECONDARY, m_fontSmall);
        }
        return;
    }
    int at = (int)(std::find(list.begin(), list.end(), m_detailStreamIndex) - list.begin());
    if (at == (int)list.size()) m_detailStreamIndex = list[at = 0];

    m_panelScroll.reveal((float)at * STREAM_H, (float)(at + 1) * STREAM_H, (float)viewH);
    m_panelScroll.tick((float)list.size() * STREAM_H, (float)viewH);
    setClip(x, top, w, viewH);
    for (int i = (int)(m_panelScroll.pos / STREAM_H); i < (int)list.size(); ++i) {
        const int ry = top + i * STREAM_H - (int)m_panelScroll.pos;
        if (ry > top + viewH) break;
        const Stream& stream = m_detailStreams[list[i]];
        const bool selected = i == at;
        fillRound(x + 12, ry + 3, w - 24, STREAM_H - 6, 12, selected ? SURFACE_HI : SURFACE);
        std::string line1, line2;
        streamLines(stream, line1, line2);
        const int tw = w - 98;
        drawTextFit(stream.addonName, x + 28, ry + 10, tw, selected ? SDL_Color{178, 160, 255, 255} : TEXT_FAINT, m_fontSmall);
        drawTextFit(line1, x + 28, ry + 30, tw, TEXT_PRIMARY, m_fontNormal);
        drawTextFit(line2, x + 28, ry + 58, tw, TEXT_SECONDARY, m_fontSmall);
        fillRound(x + w - 62, ry + STREAM_H / 2 - 19, 38, 38, 19, selected ? PURPLE : SURFACE_HI);
        drawIcon(Icon::PLAY, x + w - 42, ry + STREAM_H / 2, 20, TEXT_PRIMARY);
        hit(x, ry, w, STREAM_H, [this, index = list[i]]() {
            m_detailStreamIndex = index;
            playSelectedStream();
        });
    }
    clearClip();
    drawScrollbar(m_panelScroll, x + w - 8, top, viewH);
}

} // namespace ss
