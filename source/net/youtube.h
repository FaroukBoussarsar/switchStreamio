#pragma once

// ─────────────────────────────────────────────
// YouTube through an Invidious server (https://invidious.io)
// ─────────────────────────────────────────────

#include "../../include/types.h"
#include "http_client.h"
#include <string>
#include <vector>

namespace ss {
namespace youtube {

struct Query {
    std::string text;     // empty = the server's popular videos
    std::string channel;  // list this channel's videos instead; `sort` is then newest or popular
    std::string next;     // channel pages: token from the page before
    bool channels = false; // search for channels rather than videos
    std::string sort;     // relevance, date, views, rating
    std::string date;     // "", today, week, month, year
    std::string duration; // "", short, medium, long
    int page = 1;
};

struct Playback {
    MetaItem meta;
    std::vector<Stream> streams; // best choice for the console first
};

// Videos are library items of type "youtube" with this prefix before the video id
extern const char* const ID_PREFIX;
// Channels appear in lists as items with this prefix before the channel id
extern const char* const CHANNEL_PREFIX;

// Accepts what people type or paste: "192.168.1.20:3000", "https://host/"
std::string normalizeServer(const std::string& input);
// Video id of a youtube.com / youtu.be link, or "" when it isn't one
std::string videoIdFromUrl(const std::string& url);

// These return false with a readable message in `error`
bool list(HttpClient& http, const std::string& server, const Query& query, std::vector<MetaItem>& out, std::string& error,
          std::string* next = nullptr);
// Name, picture and subscriber count of one channel
bool channel(HttpClient& http, const std::string& server, const std::string& channelId, MetaItem& out, std::string& error);
// Latest videos of many channels, newest first. Channels that fail are skipped; false only when all do.
bool feed(HttpClient& http, const std::string& server, const std::vector<std::string>& channelIds, std::vector<MetaItem>& out,
          std::string& error);
bool open(HttpClient& http, const std::string& server, const std::string& videoId, Playback& out, std::string& error);

} // namespace youtube
} // namespace ss
