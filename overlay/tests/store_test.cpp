// SPDX-License-Identifier: GPL-2.0-only
// The overlay's file logic, on a pretend SD card in a temporary folder.
#include "../source/store.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

static int failures;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); failures++; } } while (0)

static void write(const std::string& path, const std::string& data) {
    FILE* f = fopen(path.c_str(), "wb"); fwrite(data.data(), 1, data.size(), f); fclose(f);
}
static std::string read(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb"); if (!f) return "(none)";
    char b[8192]; size_t n = fread(b, 1, sizeof(b), f); fclose(f); return std::string(b, n);
}
static bool there(const std::string& path) { struct stat st; return stat(path.c_str(), &st) == 0; }

int main() {
    char dir[] = "/tmp/kaiibo-test-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string r = dir;
    store::root = r;
    mkdir((r + "/library").c_str(), 0755);
    mkdir((r + "/library/The Legend of Zelda").c_str(), 0755);
    mkdir((r + "/library/The Legend of Zelda/Anniversary").c_str(), 0755);
    mkdir((r + "/library/Super Smash Bros").c_str(), 0755);
    const std::string link = "The Legend of Zelda/Anniversary/Link (Ocarina Of Time).bin";
    const std::string eight = "The Legend of Zelda/Anniversary/8-Bit Link.bin";
    write(r + "/library/" + link, std::string(540, 'L'));
    write(r + "/library/" + eight, std::string(540, '8'));
    write(r + "/library/The Legend of Zelda/Anniversary/._8-Bit Link.bin", "mac junk");
    write(r + "/library/The Legend of Zelda/Anniversary/notes.txt", "x");
    for (int i = 0; i < 12; i++)
        write(r + "/library/Super Smash Bros/Fighter " + std::to_string(i) + ".bin", std::string(540, char('a' + i)));

    // Browsing: folders, then figures by name; hidden files and other files left out.
    auto top = store::list("");
    CHECK(top.folders.size() == 2 && top.folders[0] == "Super Smash Bros" && top.figures.empty());
    auto zelda = store::list("The Legend of Zelda");
    CHECK(zelda.folders.size() == 1 && zelda.folders[0] == "Anniversary");
    auto ann = store::list("The Legend of Zelda/Anniversary");
    CHECK(ann.folders.empty() && ann.figures.size() == 2 && ann.figures[0] == eight && ann.figures[1] == link);
    CHECK(store::name(link) == "Link (Ocarina Of Time)");

    // Nothing on the reader.
    CHECK(store::staged().mode == store::Mode::None && !store::refresh());

    // Scan once: copied, shown, and after the module's read, recent and cleared.
    CHECK(store::put(link, store::Mode::Once));
    CHECK(read(r + "/once.bin") == std::string(540, 'L') && !there(r + "/once.tmp"));
    auto s = store::staged();
    CHECK(s.mode == store::Mode::Once && s.figure == link);
    CHECK(!store::refresh() && store::recent().empty());
    rename((r + "/once.bin").c_str(), (r + "/once-used.bin").c_str()); // The module.
    write(r + "/once-used-2.bin", "someone else's figure");
    CHECK(store::refresh());
    CHECK(store::staged().mode == store::Mode::None);
    CHECK(store::recent().size() == 1 && store::recent()[0] == link);
    CHECK(!there(r + "/once-used.bin") && read(r + "/once-used-2.bin") == "someone else's figure");
    CHECK(read(r + "/library/" + link) == std::string(540, 'L'));

    // Keep on the reader: replaces once.bin, counts as recent at once, stays until taken off.
    CHECK(store::put(link, store::Mode::Once));
    CHECK(store::put(eight, store::Mode::Keep));
    CHECK(!there(r + "/once.bin") && read(r + "/active.bin") == std::string(540, '8'));
    s = store::staged();
    CHECK(s.mode == store::Mode::Keep && s.figure == eight);
    CHECK(!store::refresh());
    CHECK(store::recent().size() == 2 && store::recent()[0] == eight);
    store::takeOffAll();
    CHECK(!there(r + "/active.bin") && store::staged().mode == store::Mode::None);
    // Taken off by hand: cleared.
    CHECK(store::put(eight, store::Mode::Keep));
    remove((r + "/active.bin").c_str());
    CHECK(store::refresh() && store::staged().mode == store::Mode::None);
    // A file put there by hand shows as unnamed.
    write(r + "/once.bin", "by hand");
    s = store::staged();
    CHECK(s.mode == store::Mode::Once && s.figure.empty());
    store::takeOffAll();
    // Taking off a once figure that was already scanned still records it.
    CHECK(store::put(link, store::Mode::Once));
    remove((r + "/once.bin").c_str());
    store::takeOffAll();
    CHECK(store::recent()[0] == link);
    // A figure missing from the library is refused and changes nothing.
    CHECK(!store::put("Nope/Missing.bin", store::Mode::Once) && store::staged().mode == store::Mode::None);

    // Recent: at most 10, newest first, no repeats.
    for (int i = 0; i < 12; i++)
        CHECK(store::put("Super Smash Bros/Fighter " + std::to_string(i) + ".bin", store::Mode::Keep));
    auto rec = store::recent();
    CHECK(rec.size() == 10 && rec[0] == "Super Smash Bros/Fighter 11.bin" && rec[9] == "Super Smash Bros/Fighter 2.bin");
    CHECK(store::put("Super Smash Bros/Fighter 5.bin", store::Mode::Keep));
    rec = store::recent();
    CHECK(rec.size() == 10 && rec[0] == "Super Smash Bros/Fighter 5.bin" && rec[9] == "Super Smash Bros/Fighter 2.bin");

    // Favourites: toggle, at most 10, gone from the list when gone from the library.
    CHECK(store::toggleFavorite(link) == store::Toggle::Added && store::isFavorite(link));
    CHECK(store::toggleFavorite(link) == store::Toggle::Removed && !store::isFavorite(link));
    for (int i = 0; i < 10; i++)
        CHECK(store::toggleFavorite("Super Smash Bros/Fighter " + std::to_string(i) + ".bin") == store::Toggle::Added);
    CHECK(store::toggleFavorite(link) == store::Toggle::Full && store::favorites().size() == 10);
    remove((r + "/library/Super Smash Bros/Fighter 0.bin").c_str());
    CHECK(store::favorites().size() == 9 && store::toggleFavorite(link) == store::Toggle::Added);

    // Pictures: only the right size.
    std::vector<unsigned char> img;
    CHECK(!store::image(link, img));
    write(r + "/library/The Legend of Zelda/Anniversary/Link (Ocarina Of Time).rgba", std::string(128 * 128 * 4, '\x7f'));
    CHECK(store::image(link, img) && img.size() == 128 * 128 * 4);
    write(r + "/library/The Legend of Zelda/Anniversary/8-Bit Link.rgba", std::string(100, '\x7f'));
    CHECK(!store::image(eight, img));

    // The owner: none, asked, the module's answers, set with its nickname.
    CHECK(store::owner() == store::Owner::None && store::ownerNickname().empty());
    CHECK(store::startOwnerCopy() && store::owner() == store::Owner::Waiting && there(r + "/owner-capture"));
    remove((r + "/owner-capture").c_str()); write(r + "/owner-result.txt", "not-registered"); // The module.
    CHECK(store::owner() == store::Owner::NotRegistered);
    CHECK(store::startOwnerCopy() && !there(r + "/owner-result.txt"));
    remove((r + "/owner-capture").c_str()); write(r + "/owner-result.txt", "failed 2115-0073");
    CHECK(store::owner() == store::Owner::Failed && store::ownerProblem() == "failed 2115-0073");
    CHECK(store::startOwnerCopy());
    std::string info(0xEC, '\x01');
    info.replace(0x10, 20, std::string("M\0i\0\xe9\0", 6) + std::string(14, '\0')); // "Mié", UTF-16
    info.replace(0x5C, 41, std::string("Owner") + std::string(36, '\0'));
    remove((r + "/owner-capture").c_str()); write(r + "/owner.bin", info); write(r + "/owner-result.txt", "ok");
    CHECK(store::owner() == store::Owner::Set && store::ownerNickname() == "Owner" && store::ownerMiiName() == "Mi\xc3\xa9");
    CHECK(store::startOwnerCopy() && store::owner() == store::Owner::Waiting);
    store::cancelOwnerCopy();
    CHECK(store::owner() == store::Owner::Set && !there(r + "/owner-capture"));
    store::deleteOwner();
    CHECK(store::owner() == store::Owner::None && !there(r + "/owner.bin") && !there(r + "/owner-result.txt"));
    write(r + "/owner.bin", "short");
    CHECK(store::owner() == store::Owner::None);

    system(("rm -rf '" + r + "'").c_str());
    printf(failures ? "%d failed\n" : "passed\n", failures);
    return failures != 0;
}
