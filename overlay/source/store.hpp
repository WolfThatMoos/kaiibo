// SPDX-License-Identifier: GPL-2.0-only
// kaiibo's files on the SD card, with no screen code, so the Mac tests it.
//
// The amiibo module reads /kaihen/kaiibo/once.bin (one scan; it then renames
// the file once-used.bin) or /kaihen/kaiibo/active.bin (until it is deleted).
// This overlay copies a figure from the library to one of them, and keeps:
//   staged.txt     what it put there: "once" or "keep", then the figure
//   favorites.txt  starred figures, at most 10
//   recent.txt     the last 10 figures scanned, newest first
// A figure is named by its path in library/, such as
// "The Legend of Zelda/Anniversary/8-Bit Link.bin". The library is never changed.
#pragma once
#include <string>
#include <vector>

namespace store {

/// The folder of it all: /kaihen/kaiibo (the tests use another).
extern std::string root;

constexpr size_t MaxFavorites = 10, MaxRecent = 10;
/// Pictures: <figure>.rgba next to its dump, ImageSize square, RGBA8888.
constexpr int ImageSize = 128;

enum class Mode { None, Once, Keep };
struct Staged {
    Mode mode = Mode::None;
    std::string figure; ///< Empty for a file that was put there by hand.
};

/// What is on the reader.
Staged staged();
/// Notices a figure that was scanned (or taken off by hand) since the last
/// look: a scanned one goes to the recent list. True if anything changed.
bool refresh();
/// Puts a figure on the reader; it replaces whatever was there.
bool put(const std::string& figure, Mode mode);
/// Takes every figure off.
void takeOffAll();

std::vector<std::string> favorites();
bool isFavorite(const std::string& figure);
enum class Toggle { Added, Removed, Full };
Toggle toggleFavorite(const std::string& figure);
std::vector<std::string> recent();

struct Folder {
    std::vector<std::string> folders; ///< Names, sorted.
    std::vector<std::string> figures; ///< Paths in the library, sorted by name.
};
/// A library folder ("" is the library itself).
Folder list(const std::string& folder);

/// The owner every virtual figure shows (owner.bin, copied by the amiibo module
/// from a real figure that has one).
enum class Owner {
    None,          ///< Not set up.
    Set,           ///< owner.bin is there.
    Waiting,       ///< Asked: the next real figure scanned in a game gives it.
    NotRegistered, ///< The figure scanned had no owner.
    Failed,        ///< Something else went wrong (see ownerProblem).
};
Owner owner();
/// The nickname in owner.bin ("" without one).
std::string ownerNickname();
/// The name of the owner's Mii in owner.bin.
std::string ownerMiiName();
/// What went wrong, as the module wrote it (such as "failed 2115-0073").
std::string ownerProblem();
/// Asks the module for the owner of the next real figure scanned.
bool startOwnerCopy();
void cancelOwnerCopy();
/// Deletes the owner (owner.bin and the setup's files). The figures' saved
/// data stays: it is the games', not the owner's.
void deleteOwner();

/// "8-Bit Link" for ".../8-Bit Link.bin".
std::string name(const std::string& figure);
/// The figure's picture, ImageSize x ImageSize RGBA8888; false if it has none.
bool image(const std::string& figure, std::vector<unsigned char>& out);

} // namespace store
