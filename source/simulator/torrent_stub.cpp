// The native torrent engine uses libnx, so the Linux simulator links this stand-in instead:
// everything except torrent playback works. Only compiled by Makefile.linux.
#include "../torrent/torrent_stream.h"

extern "C" void torrent_set_log(void (*)(const char*)) {}

namespace ss {

TorrentStream& TorrentStream::instance() {
    static TorrentStream stream;
    return stream;
}
TorrentStream::TorrentStream() {}
TorrentStream::~TorrentStream() {}
void TorrentStream::registerWithMpv(mpv_handle*) {}
void TorrentStream::startAsync(const std::string&, int, std::function<void(bool, const std::string&)> onReady) {
    onReady(false, "Torrents are not supported in the simulator");
}
void TorrentStream::cancel() {}
void TorrentStream::stop() {}
bool TorrentStream::isActive() const { return false; }
bool TorrentStream::isOpening() const { return false; }
void TorrentStream::onStreamOpened() {}
void TorrentStream::onStreamClosed() {}
int64_t TorrentStream::read(int64_t, char*, int64_t) { return -1; }
void TorrentStream::setPlayhead(int64_t) {}
void TorrentStream::setBacklog(int) {}
int64_t TorrentStream::getSize() const { return 0; }
TorrentStats TorrentStream::getStats() { return {}; }

} // namespace ss
