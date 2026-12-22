// SPDX-License-Identifier: GPL-3.0-or-later
// FULLMAP contributors, 2026. Persistent RU/EN card language.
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
struct FullmapLocale {
    std::atomic<int> mode{0}; // auto / ru / en
    std::atomic<bool> russian{true};
    std::atomic<bool> hmiRussian{true};
    std::atomic<unsigned> revision{0};
};
inline FullmapLocale &fullmap_locale() { static FullmapLocale value; return value; }
inline const char *fullmap_mode() {
    const int mode = fullmap_locale().mode.load();
    return mode == 1 ? "ru" : mode == 2 ? "en" : "auto";
}
inline const char *fullmap_text(const char *ru, const char *en) {
    return fullmap_locale().russian.load() ? ru : en;
}
inline const char *fullmap_language_path() { return "/var/opt/waze-on-cluster/state/fullmap-language"; }
inline bool fullmap_save_language(const char *path) {
    const std::string tmp = std::string(path) + ".tmp-" + std::to_string(getpid());
    const std::string text = std::string(fullmap_mode()) + "\n" + (fullmap_locale().hmiRussian.load() ? "ru\n" : "en\n");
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
    const bool next = l.mode.load() == 1 || (l.mode.load() == 0 && l.hmiRussian.load());
    if (l.russian.exchange(next) != next) l.revision.fetch_add(1);
}
inline bool fullmap_set_language(const std::string &mode, const std::string &hmi = "",
                                 const char *path = fullmap_language_path()) {
    if ((!mode.empty() && mode != "auto" && mode != "ru" && mode != "en") ||
        (!hmi.empty() && hmi != "ru" && hmi != "en")) return false;
    auto &l = fullmap_locale();
    const int oldMode = l.mode.load(); const bool oldHmi = l.hmiRussian.load();
    if (!mode.empty()) l.mode.store(mode == "ru" ? 1 : mode == "en" ? 2 : 0);
    if (!hmi.empty()) l.hmiRussian.store(hmi == "ru");
    fullmap_effective_language();
    if (oldMode == l.mode.load() && oldHmi == l.hmiRussian.load()) return true;
    if (fullmap_save_language(path)) return true;
    l.mode.store(oldMode); l.hmiRussian.store(oldHmi); fullmap_effective_language();
    return false;
}
inline bool fullmap_load_language(const char *path = fullmap_language_path()) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st; char buf[32] = {};
    const bool regular = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size < 32;
    const ssize_t n = regular ? read(fd, buf, sizeof(buf)-1) : -1; close(fd);
    if (n < 0 || n != st.st_size) return false;
    const std::string text(buf, (size_t)n); const auto pos = text.find('\n');
    if (pos == std::string::npos) return false;
    const std::string mode = text.substr(0, pos), hmi = text.substr(pos + 1);
    if ((mode != "auto" && mode != "ru" && mode != "en") || (hmi != "ru\n" && hmi != "en\n")) return false;
    fullmap_locale().mode.store(mode == "ru" ? 1 : mode == "en" ? 2 : 0);
    fullmap_locale().hmiRussian.store(hmi == "ru\n"); fullmap_effective_language();
    return true;
}
}
#endif
