// SPDX-License-Identifier: GPL-2.0-only
#include "store.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

namespace store {

std::string root = "/kaihen/kaiibo";

namespace {

std::string at(const std::string& name) { return root + "/" + name; }
std::string library(const std::string& figure) { return root + "/library/" + figure; }

bool exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

bool readAll(const std::string& path, std::vector<unsigned char>& out, size_t max) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    out.assign(max + 1, 0);
    const size_t n = fread(out.data(), 1, out.size(), f);
    fclose(f);
    out.resize(n);
    return n <= max;
}

std::vector<std::string> readLines(const std::string& path) {
    std::vector<std::string> lines;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return lines;
    char buffer[512];
    while (fgets(buffer, sizeof(buffer), f)) {
        std::string line = buffer;
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
            line.pop_back();
        if (!line.empty())
            lines.push_back(line);
    }
    fclose(f);
    return lines;
}

/// Written to a temporary file and renamed, so that no list is ever half there.
bool writeLines(const std::string& path, const std::vector<std::string>& lines) {
    const std::string temporary = path + ".tmp";
    FILE* f = fopen(temporary.c_str(), "wb");
    if (!f)
        return false;
    bool ok = true;
    for (const auto& line : lines)
        ok = ok && fputs(line.c_str(), f) >= 0 && fputc('\n', f) != EOF;
    ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(path.c_str());
        ok = rename(temporary.c_str(), path.c_str()) == 0;
    }
    if (!ok)
        remove(temporary.c_str());
    return ok;
}

bool copy(const std::string& from, const std::string& to) {
    std::vector<unsigned char> data;
    if (!readAll(from, data, 4096) || data.empty())
        return false;
    FILE* f = fopen(to.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    return fclose(f) == 0 && ok;
}

/// A list's figures that are still in the library.
std::vector<std::string> present(const std::string& file, size_t max) {
    std::vector<std::string> out;
    for (auto& figure : readLines(at(file)))
        if (out.size() < max && exists(library(figure)) &&
            std::find(out.begin(), out.end(), figure) == out.end())
            out.push_back(figure);
    return out;
}

void addRecent(const std::string& figure) {
    auto list = readLines(at("recent.txt"));
    list.erase(std::remove(list.begin(), list.end(), figure), list.end());
    list.insert(list.begin(), figure);
    if (list.size() > MaxRecent)
        list.resize(MaxRecent);
    writeLines(at("recent.txt"), list);
}

/// The module keeps each scanned once.bin as once-used.bin, once-used-2.bin
/// and so on. Those that are the same as the library's figure are only
/// this overlay's copies: they go, so they do not pile up. Any other stays.
void removeUsedCopies(const std::string& figure) {
    std::vector<unsigned char> original, used;
    if (!readAll(library(figure), original, 4096) || original.empty())
        return;
    DIR* dir = opendir(root.c_str());
    if (!dir)
        return;
    std::vector<std::string> same;
    while (dirent* entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name.rfind("once-used", 0) != 0 || name.size() < 4 ||
            name.compare(name.size() - 4, 4, ".bin"))
            continue;
        if (readAll(at(name), used, 4096) && used == original)
            same.push_back(name);
    }
    closedir(dir);
    for (const auto& name : same)
        remove(at(name).c_str());
}

bool byName(const std::string& a, const std::string& b) { return strcasecmp(a.c_str(), b.c_str()) < 0; }

} // namespace

Staged staged() {
    Staged out;
    const auto lines = readLines(at("staged.txt"));
    const bool once = exists(at("once.bin")), keep = exists(at("active.bin"));
    if (lines.size() >= 2 && (lines[0] == "once" || lines[0] == "keep")) {
        const Mode mode = lines[0] == "once" ? Mode::Once : Mode::Keep;
        if (mode == Mode::Once ? once : keep)
            return {mode, lines[1]};
    }
    // Put there some other way (by hand, or by the old package).
    if (once)
        out.mode = Mode::Once;
    else if (keep)
        out.mode = Mode::Keep;
    return out;
}

bool refresh() {
    const auto lines = readLines(at("staged.txt"));
    if (lines.size() < 2)
        return false;
    if (lines[0] == "once" && !exists(at("once.bin"))) {
        addRecent(lines[1]); // The module read it.
        removeUsedCopies(lines[1]);
    } else if (!(lines[0] == "keep" && !exists(at("active.bin")))) {
        return false; // Still there.
    }
    remove(at("staged.txt").c_str());
    return true;
}

bool put(const std::string& figure, Mode mode) {
    if (mode == Mode::None)
        return false;
    refresh();
    const std::string target = at(mode == Mode::Once ? "once.bin" : "active.bin");
    const std::string temporary = at(mode == Mode::Once ? "once.tmp" : "active.tmp");
    // Copied first and renamed after, so the module never reads half a figure.
    remove(temporary.c_str());
    if (!copy(library(figure), temporary)) {
        remove(temporary.c_str());
        return false;
    }
    // One figure on the reader at a time.
    remove(at("once.bin").c_str());
    remove(at("active.bin").c_str());
    if (rename(temporary.c_str(), target.c_str()) != 0) {
        remove(temporary.c_str());
        remove(at("staged.txt").c_str());
        return false;
    }
    writeLines(at("staged.txt"), {mode == Mode::Once ? "once" : "keep", figure});
    if (mode == Mode::Keep)
        addRecent(figure); // It stays on: the module may read it at any time.
    return true;
}

void takeOffAll() {
    refresh(); // A figure scanned before this still counts as scanned.
    remove(at("once.bin").c_str());
    remove(at("active.bin").c_str());
    remove(at("staged.txt").c_str());
}

std::vector<std::string> favorites() { return present("favorites.txt", MaxFavorites); }
std::vector<std::string> recent() { return present("recent.txt", MaxRecent); }

bool isFavorite(const std::string& figure) {
    const auto list = favorites();
    return std::find(list.begin(), list.end(), figure) != list.end();
}

Toggle toggleFavorite(const std::string& figure) {
    auto list = favorites();
    const auto found = std::find(list.begin(), list.end(), figure);
    if (found != list.end()) {
        list.erase(found);
        writeLines(at("favorites.txt"), list);
        return Toggle::Removed;
    }
    if (list.size() >= MaxFavorites)
        return Toggle::Full;
    list.push_back(figure);
    writeLines(at("favorites.txt"), list);
    return Toggle::Added;
}

Folder list(const std::string& folder) {
    Folder out;
    const std::string prefix = folder.empty() ? "" : folder + "/";
    DIR* dir = opendir((root + "/library/" + folder).c_str());
    if (!dir)
        return out;
    while (dirent* entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name.empty() || name[0] == '.')
            continue; // Also macOS's ._ files.
        const std::string path = root + "/library/" + prefix + name;
        struct stat st;
        if (stat(path.c_str(), &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            out.folders.push_back(name);
        else if (name.size() > 4 && !strcasecmp(name.c_str() + name.size() - 4, ".bin"))
            out.figures.push_back(prefix + name);
    }
    closedir(dir);
    std::sort(out.folders.begin(), out.folders.end(), byName);
    std::sort(out.figures.begin(), out.figures.end(),
              [](const std::string& a, const std::string& b) { return byName(name(a), name(b)); });
    return out;
}

// The SDK's RegisterInfo, as the module copies it (read from a real one): the
// owner's Mii as a CharInfo (0x58 bytes: its name, UTF-16, 10 characters at
// 0x10), the date it was registered (4), then the nickname, UTF-8, at most 40
// bytes and its end.
constexpr size_t OwnerSize = 0xEC, MiiNameAt = 0x10, MiiNameMax = 10, NicknameAt = 0x5C, NicknameMax = 40;

Owner owner() {
    if (exists(at("owner-capture")))
        return Owner::Waiting;
    const auto result = readLines(at("owner-result.txt"));
    const std::string last = result.empty() ? "" : result[0];
    std::vector<unsigned char> data;
    const bool set = readAll(at("owner.bin"), data, OwnerSize) && data.size() == OwnerSize;
    if (last == "not-registered")
        return Owner::NotRegistered;
    if (!last.empty() && last != "ok")
        return Owner::Failed;
    return set ? Owner::Set : Owner::None;
}

std::string ownerNickname() {
    std::vector<unsigned char> data;
    if (!readAll(at("owner.bin"), data, OwnerSize) || data.size() != OwnerSize)
        return "";
    size_t n = 0;
    while (n < NicknameMax && data[NicknameAt + n])
        n++;
    return std::string(reinterpret_cast<const char*>(data.data() + NicknameAt), n);
}

std::string ownerMiiName() {
    std::vector<unsigned char> data;
    if (!readAll(at("owner.bin"), data, OwnerSize) || data.size() != OwnerSize)
        return "";
    std::string out;
    for (size_t i = 0; i < MiiNameMax; i++) {
        const unsigned c = data[MiiNameAt + 2 * i] | data[MiiNameAt + 2 * i + 1] << 8;
        if (!c)
            break;
        if (c >= 0xD800 && c < 0xE000)
            continue; // (no surrogate pairs in a Mii's name)
        if (c < 0x80) {
            out += char(c);
        } else if (c < 0x800) {
            out += char(0xC0 | c >> 6), out += char(0x80 | (c & 0x3F));
        } else {
            out += char(0xE0 | c >> 12), out += char(0x80 | ((c >> 6) & 0x3F)), out += char(0x80 | (c & 0x3F));
        }
    }
    return out;
}

std::string ownerProblem() {
    const auto result = readLines(at("owner-result.txt"));
    return result.empty() ? "" : result[0];
}

bool startOwnerCopy() {
    remove(at("owner-result.txt").c_str());
    return writeLines(at("owner-capture"), {"1"});
}

void deleteOwner() {
    remove(at("owner.bin").c_str());
    cancelOwnerCopy();
}

void cancelOwnerCopy() {
    remove(at("owner-capture").c_str());
    remove(at("owner-result.txt").c_str());
}

std::string name(const std::string& figure) {
    const size_t slash = figure.rfind('/');
    std::string out = slash == std::string::npos ? figure : figure.substr(slash + 1);
    if (out.size() > 4 && !strcasecmp(out.c_str() + out.size() - 4, ".bin"))
        out.resize(out.size() - 4);
    return out;
}

bool image(const std::string& figure, std::vector<unsigned char>& out) {
    if (figure.size() < 4)
        return false;
    const std::string path = library(figure.substr(0, figure.size() - 4) + ".rgba");
    const size_t size = size_t(ImageSize) * ImageSize * 4;
    return readAll(path, out, size) && out.size() == size;
}

} // namespace store
