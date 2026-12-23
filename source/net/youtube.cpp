#include "youtube.h"
#include "../core/addon_manager.h"
#include <algorithm>
#include <cstdlib>
#include <rapidjson/document.h>

namespace ss {
namespace youtube {

using rapidjson::Value;

const char* const ID_PREFIX = "ytv:";

static std::string str(const Value& o, const char* key) {
    return o.IsObject() && o.HasMember(key) && o[key].IsString() ? o[key].GetString() : "";
}

// Numbers arrive as JSON numbers or as strings depending on the field ("bitrate", "itag")
static int64_t num(const Value& o, const char* key) {
    if (!o.IsObject() || !o.HasMember(key)) return 0;
    if (o[key].IsInt64()) return o[key].GetInt64();
    return o[key].IsString() ? strtoll(o[key].GetString(), nullptr, 10) : 0;
}

static bool flag(const Value& o, const char* key) {
    return o.IsObject() && o.HasMember(key) && o[key].IsBool() && o[key].GetBool();
}

static std::string absolute(const std::string& server, const std::string& url) {
    if (url.rfind("//", 0) == 0) return "https:" + url;
    return !url.empty() && url[0] == '/' ? server + url : url;
}

static std::string encode(const std::string& s) {
    static const char HEX[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
        else (out += '%') += {HEX[c >> 4], HEX[c & 15]};
    }
    return out;
}

static std::string clock(int64_t seconds) {
    char buf[32];
    if (seconds >= 3600) snprintf(buf, sizeof(buf), "%d:%02d:%02d", (int)(seconds / 3600), (int)(seconds / 60 % 60), (int)(seconds % 60));
    else snprintf(buf, sizeof(buf), "%d:%02d", (int)(seconds / 60), (int)(seconds % 60));
    return buf;
}

static std::string views(int64_t n) {
    char buf[32];
    if (n >= 1000000000) snprintf(buf, sizeof(buf), "%.1fB views", n / 1e9);
    else if (n >= 1000000) snprintf(buf, sizeof(buf), "%.1fM views", n / 1e6);
    else if (n >= 1000) snprintf(buf, sizeof(buf), "%dK views", (int)(n / 1000));
    else snprintf(buf, sizeof(buf), "%d views", (int)n);
    return buf;
}

static bool validId(const std::string& id) {
    if (id.size() != 11) return false;
    for (unsigned char c : id) if (!isalnum(c) && c != '-' && c != '_') return false;
    return true;
}

static MetaItem parseVideo(const Value& v, const std::string& server) {
    MetaItem m;
    const std::string id = str(v, "videoId");
    m.name = str(v, "title");
    if (!validId(id) || m.name.empty()) return MetaItem();
    m.id = ID_PREFIX + id;
    m.type = "youtube";
    if (flag(v, "liveNow")) m.runtime = "LIVE";
    else if (num(v, "lengthSeconds") > 0) m.runtime = clock(num(v, "lengthSeconds"));

    m.description = str(v, "author");
    if (num(v, "viewCount") > 0) m.description += "  •  " + views(num(v, "viewCount"));
    if (!str(v, "publishedText").empty()) m.description += "  •  " + str(v, "publishedText");

    // The smallest thumbnail that is sharp at card size
    int64_t best = 0;
    if (v.HasMember("videoThumbnails") && v["videoThumbnails"].IsArray()) {
        for (const auto& t : v["videoThumbnails"].GetArray()) {
            const int64_t w = num(t, "width");
            const std::string url = str(t, "url");
            if (url.empty()) continue;
            const bool better = best < 300 ? w > best : (w >= 300 && w < best);
            if (m.poster.empty() || better) {
                m.poster = absolute(server, url);
                best = w;
            }
        }
    }
    return m;
}

static bool fetch(HttpClient& http, const std::string& url, rapidjson::Document& doc, std::string& error) {
    HttpResponse res = http.get(url, 25);
    doc.Parse(res.body.c_str(), res.body.size());
    if (!doc.HasParseError() && doc.IsObject() && !str(doc, "error").empty()) {
        error = str(doc, "error");
        if (error.size() > 200) error = error.substr(0, 200) + "...";
        return false;
    }
    if (res.ok() && !doc.HasParseError()) return true;
    if (res.statusCode <= 0) error = "Could not reach the YouTube server";
    else if (res.ok()) error = "That address is not an Invidious server, or its API is turned off";
    else error = "The YouTube server answered with error " + std::to_string(res.statusCode);
    return false;
}

std::string normalizeServer(const std::string& input) {
    // Same rules as addon links: adds the scheme and drops spaces and trailing slashes
    std::string url = AddonManager::normalizeAddonUrl(input);
    const size_t path = url.find('/', url.find("://") == std::string::npos ? 0 : url.find("://") + 3);
    return url.substr(0, path);
}

std::string videoIdFromUrl(const std::string& url) {
    if (url.find("youtube.com/") == std::string::npos && url.find("youtu.be/") == std::string::npos) return "";
    for (const char* marker : {"youtu.be/", "?v=", "&v=", "/shorts/", "/live/", "/embed/"}) {
        const size_t at = url.find(marker);
        if (at == std::string::npos) continue;
        const std::string id = url.substr(at + std::string(marker).size(), 11);
        if (validId(id)) return id;
    }
    return "";
}

bool list(HttpClient& http, const std::string& server, const Query& q, std::vector<MetaItem>& out, std::string& error) {
    std::string url = server + "/api/v1/popular";
    if (!q.text.empty()) {
        url = server + "/api/v1/search?type=video&q=" + encode(q.text) + "&page=" + std::to_string(q.page);
        if (!q.sort.empty()) url += "&sort=" + q.sort;
        if (!q.date.empty()) url += "&date=" + q.date;
        if (!q.duration.empty()) url += "&duration=" + q.duration;
    }
    rapidjson::Document doc;
    if (!fetch(http, url, doc, error)) return false;
    if (!doc.IsArray()) {
        error = "Unexpected answer from the YouTube server";
        return false;
    }
    for (const auto& v : doc.GetArray()) {
        if (!v.IsObject()) continue;
        MetaItem m = parseVideo(v, server);
        if (!m.id.empty()) out.push_back(std::move(m));
    }
    return true;
}

bool open(HttpClient& http, const std::string& server, const std::string& videoId, Playback& out, std::string& error) {
    rapidjson::Document doc;
    // local=true: the server relays the video, whose links otherwise only work from the server's own address
    if (!fetch(http, server + "/api/v1/videos/" + videoId + "?local=true", doc, error)) return false;
    if (!doc.IsObject()) {
        error = "Unexpected answer from the YouTube server";
        return false;
    }
    out.meta = parseVideo(doc, server);

    auto add = [&](const std::string& url, const std::string& audio, const std::string& name) {
        Stream s;
        s.url = absolute(server, url);
        s.audioUrl = absolute(server, audio);
        s.name = name;
        s.addonName = "YouTube";
        out.streams.push_back(std::move(s));
    };
    if (flag(doc, "liveNow") && !str(doc, "hlsUrl").empty()) {
        add(str(doc, "hlsUrl"), "", "Live");
        return true;
    }

    // Separate H.264 video and AAC audio, which the console decodes in hardware
    struct Video {
        int height, fps;
        int64_t bitrate;
        std::string url;
    };
    std::vector<Video> videos;
    std::string audio;
    int64_t audioRate = -1;
    if (doc.HasMember("adaptiveFormats") && doc["adaptiveFormats"].IsArray()) {
        for (const auto& f : doc["adaptiveFormats"].GetArray()) {
            const std::string type = str(f, "type"), url = str(f, "url");
            if (url.empty()) continue;
            if (type.rfind("audio/mp4", 0) == 0) {
                if (num(f, "bitrate") > audioRate) {
                    audioRate = num(f, "bitrate");
                    audio = url;
                }
            } else if (type.rfind("video/mp4", 0) == 0 && type.find("avc1") != std::string::npos) {
                std::string label = str(f, "qualityLabel");
                if (label.empty()) label = str(f, "resolution");
                const int height = atoi(label.c_str());
                if (height > 0 && height <= 1080) videos.push_back({height, (int)num(f, "fps"), num(f, "bitrate"), url});
            }
        }
    }
    std::stable_sort(videos.begin(), videos.end(), [](const Video& a, const Video& b) {
        // 720p first: it matches the handheld screen and keeps the stream light. Others follow, best first.
        if ((a.height == 720) != (b.height == 720)) return a.height == 720;
        return a.height != b.height ? a.height > b.height : a.bitrate > b.bitrate;
    });
    if (!audio.empty()) {
        for (size_t i = 0; i < videos.size(); ++i) {
            if (i && videos[i].height == videos[i - 1].height) continue;
            add(videos[i].url, audio, std::to_string(videos[i].height) + "p" + (videos[i].fps > 30 ? std::to_string(videos[i].fps) : ""));
        }
    }
    // Ready-made files with sound, usually 360p
    if (doc.HasMember("formatStreams") && doc["formatStreams"].IsArray()) {
        for (const auto& f : doc["formatStreams"].GetArray()) {
            const std::string label = str(f, "qualityLabel");
            const std::string name = label.empty() ? str(f, "quality") : label;
            bool listed = false;
            for (const auto& have : out.streams) listed = listed || have.name == name;
            if (!listed && !str(f, "url").empty()) add(str(f, "url"), "", name);
        }
    }
    if (out.streams.empty()) {
        error = "The YouTube server has no playable version of this video";
        return false;
    }
    return true;
}

} // namespace youtube
} // namespace ss
