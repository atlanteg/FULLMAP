// SPDX-License-Identifier: GPL-3.0-or-later
// FULLMAP contributors, 2026. Persistent card language.
#ifndef FULLMAP_LOCALE_H
#define FULLMAP_LOCALE_H
#include <atomic>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
namespace woc {
static constexpr const char *kFullmapLanguages[] = {
    "auto", "ru", "en", "mk", "sr", "de", "he", "ar", "fr", "fr-CA",
    "zh-CN", "zh-TW", "hi", "es", "es-US", "pt", "pt-BR", "ja", "tr"
};

inline int fullmap_language_id(const std::string &code) {
    for (unsigned i = 0; i < sizeof(kFullmapLanguages) / sizeof(kFullmapLanguages[0]); ++i)
        if (code == kFullmapLanguages[i]) return (int)i;
    return -1;
}

struct FullmapLocale {
    std::atomic<int> mode{0};
    std::atomic<int> effective{1};
    std::atomic<int> hmi{1};
    std::atomic<unsigned> revision{0};
};
inline FullmapLocale &fullmap_locale() { static FullmapLocale value; return value; }
inline const char *fullmap_mode() {
    return kFullmapLanguages[fullmap_locale().mode.load()];
}
inline const char *fullmap_language() {
    return kFullmapLanguages[fullmap_locale().effective.load()];
}
inline bool fullmap_has_card_fonts() { return fullmap_locale().effective.load() > 2; }
inline bool fullmap_rtl() {
    return std::strcmp(fullmap_language(), "he") == 0 || std::strcmp(fullmap_language(), "ar") == 0;
}
const char *fullmap_text(const char *ru, const char *en);
inline const char *fullmap_language_path() { return "/var/opt/fullmap-map/state/fullmap-language"; }
inline bool fullmap_save_language(const char *path) {
    const std::string tmp = std::string(path) + ".tmp-" + std::to_string(getpid());
    const std::string text = std::string(fullmap_mode()) + "\n" + kFullmapLanguages[fullmap_locale().hmi.load()] + "\n";
    const int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0) return false;
    size_t offset = 0;
    while (offset < text.size()) {
        const ssize_t n = write(fd, text.data() + offset, text.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        offset += (size_t)n;
    }
    bool ok = offset == text.size() && fsync(fd) == 0;
    if (close(fd) != 0) ok = false;
    if (ok) ok = rename(tmp.c_str(), path) == 0;
    if (!ok) unlink(tmp.c_str());
    return ok;
}
inline void fullmap_effective_language() {
    auto &l = fullmap_locale();
    const int mode = l.mode.load();
    const int next = mode ? mode : l.hmi.load();
    if (l.effective.exchange(next) != next) l.revision.fetch_add(1);
}
inline void fullmap_apply_language_mode(const std::string &mode) {
    const int id = fullmap_language_id(mode);
    if (id < 0) return;
    fullmap_locale().mode.store(id);
    fullmap_effective_language();
}
inline bool fullmap_set_language(const std::string &mode, const std::string &hmi = "",
                                 const char *path = fullmap_language_path()) {
    auto &l = fullmap_locale();
    const int oldMode = l.mode.load(), oldHmi = l.hmi.load();
    const int nextMode = mode.empty() ? oldMode : fullmap_language_id(mode);
    const int nextHmi = hmi.empty() ? oldHmi : fullmap_language_id(hmi);
    if (nextMode < 0 || nextHmi <= 0) return false;
    if (nextMode == oldMode && nextHmi == oldHmi) return true;
    l.mode.store(nextMode);
    l.hmi.store(nextHmi);
    if (!fullmap_save_language(path)) {
        l.mode.store(oldMode);
        l.hmi.store(oldHmi);
        return false;
    }
    fullmap_effective_language();
    return true;
}
inline bool fullmap_load_language(const char *path = fullmap_language_path()) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st; char buf[32] = {};
    const bool regular = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size < 32;
    const ssize_t n = regular ? read(fd, buf, sizeof(buf)-1) : -1; close(fd);
    if (n < 0 || n != st.st_size) return false;
    const std::string text(buf, (size_t)n); const auto pos = text.find('\n');
    if (pos == std::string::npos || text.back() != '\n') return false;
    const int mode = fullmap_language_id(text.substr(0, pos));
    const int hmi = fullmap_language_id(text.substr(pos + 1, text.size() - pos - 2));
    if (mode < 0 || hmi <= 0) return false;
    fullmap_locale().mode.store(mode);
    fullmap_locale().hmi.store(hmi);
    fullmap_effective_language();
    return true;
}
}
#endif
