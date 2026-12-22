// SPDX-License-Identifier: GPL-2.0-only
// kaiibo: puts a virtual amiibo on the reader for the amiibo module
// (/kaihen/subsdks/kaiibo.nso). The files are store.cpp's; this is the screens.
//
//   Main     Scan once / Keep on the reader / Take off all, and what is on the reader
//   Choose   Favorites / Browse / Recently Scanned, and the last scanned figure
//   Figures  a library folder, the favourites or the recent figures:
//            A puts one on the reader (back to Main), Y stars or unstars it
//   R3 (alone), on any screen: a screenshot in /config/kaiibo/shots
#define TESLA_INIT_IMPL
#include <tesla.hpp>

#include <ctime>
#include <sys/stat.h>

#include "shot.hpp"
#include "store.hpp"

namespace {

bool g_shot = false; ///< R3 was pressed: the next frame drawn is saved.

/// R3 pressed with no other button held (Ultrahand's own combo, L + Down + R3,
/// has it). The D-pad doesn't count: pressing the stick in tilts it, and a tilt
/// reads as the D-pad.
bool shotKey(u64 keysDown, u64 keysHeld) {
    constexpr u64 others = KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_ZL | KEY_ZR | KEY_PLUS | KEY_MINUS;
    if (!(keysDown & KEY_RSTICK) || (keysHeld & others))
        return false;
    g_shot = true;
    return true;
}

/// Saves the frame just drawn as /config/kaiibo/shots/kaiibo-<date>-<time>.png.
void saveShot(tsl::gfx::Renderer* r) {
    g_shot = false;
    const auto* frame = static_cast<const u16*>(r->getCurrentFramebuffer());
    if (!frame)
        return;
    mkdir("/config", 0777);
    mkdir("/config/kaiibo", 0777);
    mkdir("/config/kaiibo/shots", 0777);
    char stamp[32] = "shot";
    const std::time_t now = std::time(nullptr);
    if (const std::tm* t = std::localtime(&now))
        std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", t);
    std::string path;
    for (int n = 1; n < 100; n++) { // (never over an earlier one)
        path = std::string("/config/kaiibo/shots/kaiibo-") + stamp + (n > 1 ? "-" + std::to_string(n) : "") + ".png";
        struct stat st;
        if (stat(path.c_str(), &st) != 0)
            break;
    }
    std::FILE* file = std::fopen(path.c_str(), "wb");
    bool ok = file && shot::writePng(file, frame, tsl::gfx::Renderer::physWidth(), tsl::gfx::Renderer::physHeight());
    if (file && std::fclose(file) != 0)
        ok = false;
    if (!ok)
        std::remove(path.c_str());
    tsl::notification->show(ok ? "Screenshot saved" : "Could not save the screenshot");
}

/// Every screen's frame: saves itself when R3 asked for it.
class Frame : public tsl::elm::OverlayFrame {
public:
    using tsl::elm::OverlayFrame::OverlayFrame;
    void draw(tsl::gfx::Renderer* r) override {
        tsl::elm::OverlayFrame::draw(r);
        if (g_shot)
            saveShot(r);
    }
};

constexpr int Picture = store::ImageSize;

/// What a screen shows of a figure: its name and picture, loaded once.
struct Shown {
    std::string figure;
    std::string name;
    std::vector<unsigned char> image;
    bool hasImage = false;
    void set(const std::string& to) {
        if (to == figure && !name.empty())
            return;
        figure = to;
        name = to.empty() ? "" : store::name(to);
        hasImage = !to.empty() && store::image(to, image);
        if (!hasImage)
            std::vector<unsigned char>().swap(image);
    }
};

/// Set when a figure was put on the reader: each screen above Main goes back to it.
bool g_toMain;
/// Set when anything changed that Main shows.
bool g_changed;

/// Splits text into lines no wider than width (a word longer than that is cut
/// when drawn), at most maxLines.
std::vector<std::string> wrap(tsl::gfx::Renderer* r, const std::string& text, s32 width, u32 size,
                              size_t maxLines = 3) {
    std::vector<std::string> lines;
    std::string line;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(' ', at);
        if (end == std::string::npos)
            end = text.size();
        const std::string word = text.substr(at, end - at);
        const std::string longer = line.empty() ? word : line + " " + word;
        if (!line.empty() && r->drawString(longer, false, 0, 0, size, tsl::defaultTextColor, 0, false).first > width) {
            lines.push_back(line);
            line = word;
        } else {
            line = longer;
        }
        at = end + 1;
    }
    if (!line.empty())
        lines.push_back(line);
    if (lines.size() > maxLines) {
        lines.resize(maxLines);
        lines.back() += "\u2026";
    }
    return lines;
}

/// A figure's picture and its name beside it (all of it, over several lines),
/// then the caption, if any; without a figure, the empty text.
tsl::elm::CustomDrawer* figureView(const Shown* shown, std::function<std::string()> caption, std::string empty) {
    return new tsl::elm::CustomDrawer([shown, caption, empty](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
        (void)h;
        s32 textX = x + 20;
        if (shown->hasImage) {
            r->drawBitmap(x + 16, y + 8, Picture, Picture, shown->image.data());
            textX = x + 16 + Picture + 16;
        }
        const s32 width = x + w - textX - 12;
        if (shown->name.empty()) {
            const std::string text = caption ? caption() : ""; // (a file put there by hand)
            r->drawString(text.empty() ? empty : text, false, textX, y + 40, 18, tsl::offTextColor, width);
            return;
        }
        s32 lineY = y + 40;
        for (const auto& line : wrap(r, shown->name, width, 22)) {
            r->drawString(line, false, textX, lineY, 22, tsl::defaultTextColor, width);
            lineY += 28;
        }
        const std::string text = caption ? caption() : "";
        if (!text.empty())
            r->drawString(text, false, textX, lineY + 4, 16, tsl::offTextColor, width);
    });
}

/// The footer's A label: "Load" and Y "Star" on the figure lists, "OK" elsewhere.
enum class Footer { Ok, Main, Figures };
void footer(Footer kind) {
    static const std::string ok = ult::OK;
    static const std::string main = ok + ult::GAP_1 + "\uE0E2" + ult::GAP_2 + "Settings";
    static const std::string load = "Load" + ult::GAP_1 + "\uE0E3" + ult::GAP_2 + "Star";
    static bool once;
    if (!once) {
        once = true;
        // Y's glyph coloured as the other buttons' (libtesla's list of them is
        // filled at start-up; it is only read while drawing).
        auto& buttons = const_cast<std::vector<std::string>&>(tsl::s_footerSpecialChars);
        buttons.push_back("\uE0E3");
    }
    const std::string& want = kind == Footer::Figures ? load : kind == Footer::Main ? main : ok;
    if (ult::OK != want)
        ult::OK = want;
}

std::string withStar(const std::string& figure) { return store::isFavorite(figure) ? ult::STAR_SYMBOL : ""; }

/// A list item for a figure: A puts it on the reader, Y stars it.
tsl::elm::ListItem* figureItem(const std::string& figure, store::Mode mode, std::string label = {}) {
    auto* item = new tsl::elm::ListItem(label.empty() ? store::name(figure) : label, withStar(figure));
    item->setClickListener([item, figure, mode](u64 keys) {
        if (keys & KEY_A) {
            if (store::put(figure, mode)) {
                g_toMain = g_changed = true;
            } else {
                tsl::notification->show("Could not copy " + store::name(figure));
            }
            return true;
        }
        if (keys & KEY_Y) {
            switch (store::toggleFavorite(figure)) {
                case store::Toggle::Added: item->setValue(ult::STAR_SYMBOL); break;
                case store::Toggle::Removed: item->setValue(""); break;
                case store::Toggle::Full:
                    tsl::notification->show("Favorites are full (10): unstar one first");
                    break;
            }
            return true;
        }
        return false;
    });
    return item;
}

/// Goes back to Main from a screen above it, once a figure is on the reader.
class Screen : public tsl::Gui {
public:
    explicit Screen(u32 depth) : m_depth(depth) {}
    void update() override {
        if (g_toMain) {
            tsl::goBack(m_depth); // (this screen is gone after it: nothing else here)
            return;
        }
        footer(m_figures ? Footer::Figures : Footer::Ok);
    }
    bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState&, HidAnalogStickState,
                     HidAnalogStickState) override {
        return shotKey(keysDown, keysHeld);
    }

protected:
    const u32 m_depth; ///< How many screens above Main.
    bool m_figures = false; ///< A list of figures: A loads, Y stars.
};

/// Paragraphs of text, wrapped, in a list (height: what they need at most).
tsl::elm::CustomDrawer* textBlock(std::function<std::vector<std::string>()> paragraphs) {
    return new tsl::elm::CustomDrawer([paragraphs](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
        (void)h;
        s32 lineY = y + 24;
        for (const auto& paragraph : paragraphs()) {
            for (const auto& line : wrap(r, paragraph, w - 40, 18, 8)) {
                r->drawString(line, false, x + 20, lineY, 18, tsl::defaultTextColor, w - 40);
                lineY += 24;
            }
            lineY += 10;
        }
    });
}

/// What the owner setup shows of where it is.
std::string ownerStatus() {
    const bool had = !store::ownerNickname().empty();
    switch (store::owner()) {
        case store::Owner::Set: {
            return "Set up.";
        }
        case store::Owner::Waiting:
            return "Waiting: scan your amiibo in a game.";
        case store::Owner::NotRegistered:
            return std::string("That amiibo has no owner yet: register one first (step 1), then try again.") +
                   (had ? " Your earlier owner is kept." : "");
        case store::Owner::Failed:
            return "Could not copy it (" + store::ownerProblem() + "). Try again." +
                   (had ? " Your earlier owner is kept." : "");
        case store::Owner::None: break;
    }
    return "Not set up.";
}

const char* modeTitle(store::Mode mode) { return mode == store::Mode::Once ? "Scan once" : "Keep on the reader"; }

enum class Kind { Folder, Favorites, Recent };

class FiguresGui : public Screen {
public:
    FiguresGui(u32 depth, store::Mode mode, Kind kind, std::string folder = {})
        : Screen(depth), m_mode(mode), m_kind(kind), m_folder(std::move(folder)) {
        m_figures = true;
    }

    tsl::elm::Element* createUI() override {
        std::string title = m_kind == Kind::Favorites ? "Favorites" : m_kind == Kind::Recent ? "Recently Scanned" : "Browse";
        if (m_kind == Kind::Folder && !m_folder.empty())
            title = m_folder.substr(m_folder.rfind('/') == std::string::npos ? 0 : m_folder.rfind('/') + 1);
        auto* frame = new Frame(title, modeTitle(m_mode));
        auto* list = new tsl::elm::List();
        if (m_kind == Kind::Folder) {
            const auto content = store::list(m_folder);
            for (const auto& name : content.folders) {
                const std::string path = m_folder.empty() ? name : m_folder + "/" + name;
                auto* item = new tsl::elm::ListItem(name, ult::DROPDOWN_SYMBOL);
                const u32 depth = m_depth + 1;
                const store::Mode mode = m_mode;
                item->setClickListener([depth, mode, path](u64 keys) {
                    if (!(keys & KEY_A))
                        return false;
                    tsl::changeTo<FiguresGui>(depth, mode, Kind::Folder, path);
                    return true;
                });
                list->addItem(item);
            }
            for (const auto& figure : content.figures)
                list->addItem(figureItem(figure, m_mode));
            if (content.folders.empty() && content.figures.empty())
                list->addItem(new tsl::elm::ListItem(m_folder.empty() ? "No library: /kaihen/kaiibo/library" : "Empty folder"));
        } else {
            const auto figures = m_kind == Kind::Favorites ? store::favorites() : store::recent();
            for (const auto& figure : figures)
                list->addItem(figureItem(figure, m_mode));
            if (figures.empty())
                list->addItem(new tsl::elm::ListItem(m_kind == Kind::Favorites ? "None yet: \uE0E3 stars a figure"
                                                                               : "None scanned yet"));
        }
        frame->setContent(list);
        return frame;
    }

private:
    const store::Mode m_mode;
    const Kind m_kind;
    const std::string m_folder;
};

class ChooseGui : public Screen {
public:
    explicit ChooseGui(store::Mode mode) : Screen(1), m_mode(mode) {}

    tsl::elm::Element* createUI() override {
        auto* frame = new Frame(modeTitle(m_mode), "Choose a figure");
        auto* list = new tsl::elm::List();
        const store::Mode mode = m_mode;
        const struct { const char* label; Kind kind; } entries[] = {
            {"Favorites", Kind::Favorites}, {"Browse", Kind::Folder}, {"Recently Scanned", Kind::Recent}};
        for (const auto& entry : entries) {
            auto* item = new tsl::elm::ListItem(entry.label, ult::DROPDOWN_SYMBOL);
            const Kind kind = entry.kind;
            item->setClickListener([mode, kind](u64 keys) {
                if (!(keys & KEY_A))
                    return false;
                tsl::changeTo<FiguresGui>(2, mode, kind);
                return true;
            });
            list->addItem(item);
        }
        list->addItem(new tsl::elm::CategoryHeader("Last scanned"));
        const auto recent = store::recent();
        m_last.set(recent.empty() ? "" : recent[0]);
        list->addItem(figureView(&m_last, nullptr, "None yet"), Picture + 16);
        frame->setContent(list);
        return frame;
    }

private:
    const store::Mode m_mode;
    Shown m_last;
};

/// The owner every virtual figure shows. Set up: it is ready, and can be
/// deleted. Otherwise: it is copied by the amiibo module from a real amiibo
/// that has one, the next time that amiibo is scanned in a game.
class OwnerGui : public Screen {
public:
    OwnerGui() : Screen(2) {}

    tsl::elm::Element* createUI() override {
        auto* frame = new Frame("Owner", "Your Mii and nickname");
        auto* list = new tsl::elm::List();
        m_set = store::owner() == store::Owner::Set;
        list->addItem(textBlock([this] { return std::vector<std::string>{m_status}; }), 110);
        m_button = new tsl::elm::ListItem("");
        m_button->setClickListener([this](u64 keys) {
            if (!(keys & KEY_A))
                return false;
            if (m_set) {
                if (!m_confirm) { // Asked twice: it only comes back by setting it up again.
                    m_confirm = true;
                    m_button->setText("Press A again to delete");
                    return true;
                }
                store::deleteOwner();
                m_rebuild = true;
            } else if (store::owner() == store::Owner::Waiting) {
                store::cancelOwnerCopy();
            } else {
                store::takeOffAll(); // The next scan must be the real amiibo.
                g_changed = true;
                if (!store::startOwnerCopy())
                    tsl::notification->show("Could not write to the SD card");
            }
            load();
            return true;
        });
        list->addItem(m_button);
        if (m_set) {
            list->addItem(textBlock([] {
                              return std::vector<std::string>{
                                  "Deleting it leaves every virtual amiibo without an owner until one is set "
                                  "up again. Their saved game data stays.",
                              };
                          }),
                          90);
        } else {
            list->addItem(new tsl::elm::CategoryHeader("How to set it up"));
            list->addItem(textBlock([] {
                              return std::vector<std::string>{
                                  "1. Register an owner (your Mii) and a nickname on an amiibo you own, in "
                                  "System Settings \u2192 amiibo. This nickname will be used on all registered "
                                  "amiibo.",
                                  "2. Start any game that uses an amiibo that is registered, e.g. Kirby Air "
                                  "Riders.",
                                  "3. Choose Copy from my amiibo above. It takes the virtual amiibo off the "
                                  "reader automatically.",
                                  "The amiibo is then registered. Every virtual amiibo then shows your Mii and "
                                  "that nickname.",
                              };
                          }),
                          400);
        }
        load();
        frame->setContent(list);
        return frame;
    }

    void update() override {
        Screen::update();
        if (g_toMain)
            return;
        if (++m_frames >= 60) { // The module may have copied it.
            m_frames = 0;
            load();
            if ((store::owner() == store::Owner::Set) != m_set)
                m_rebuild = true;
        }
        if (m_rebuild)
            tsl::swapTo<OwnerGui>(); // (this screen is gone after it: nothing else here)
    }

private:
    void load() {
        if (m_set) {
            const std::string nickname = store::ownerNickname(), mii = store::ownerMiiName();
            m_status = "Registered and ready." + (mii.empty() ? std::string() : " Mii: " + mii + ".") +
                       (nickname.empty() ? std::string() : " Nickname: " + nickname + ".") +
                       " Every virtual amiibo shows this owner.";
            if (!m_confirm)
                m_button->setText("Delete owner");
            return;
        }
        m_status = ownerStatus();
        m_button->setText(store::owner() == store::Owner::Waiting ? "Cancel copying" : "Copy from my amiibo");
    }

    bool m_set = false;     ///< Built for an owner that is set up.
    bool m_confirm = false; ///< Delete was pressed once.
    bool m_rebuild = false;
    std::string m_status;
    tsl::elm::ListItem* m_button = nullptr;
    u32 m_frames = 0;
};

/// Settings: only the owner, for now.
class SettingsGui : public Screen {
public:
    SettingsGui() : Screen(1) {}

    tsl::elm::Element* createUI() override {
        auto* frame = new Frame("Settings", "kaiibo");
        auto* list = new tsl::elm::List();
        m_owner = new tsl::elm::ListItem("Owner", "");
        m_owner->setClickListener([](u64 keys) {
            if (!(keys & KEY_A))
                return false;
            tsl::changeTo<OwnerGui>();
            return true;
        });
        list->addItem(m_owner);
        load();
        frame->setContent(list);
        return frame;
    }

    void update() override {
        Screen::update();
        if (g_toMain)
            return;
        if (++m_frames >= 30) {
            m_frames = 0;
            load();
        }
    }

private:
    void load() {
        switch (store::owner()) {
            case store::Owner::Set: m_owner->setValue("Registered"); break;
            case store::Owner::Waiting: m_owner->setValue("Waiting"); break;
            default: m_owner->setValue("Not set up"); break;
        }
    }

    tsl::elm::ListItem* m_owner = nullptr;
    u32 m_frames = 0;
};

class MainGui : public tsl::Gui {
public:
    tsl::elm::Element* createUI() override {
        auto* frame = new Frame("kaiibo", APP_VERSION);
        auto* list = new tsl::elm::List();
        auto* once = new tsl::elm::ListItem("Scan once", ult::DROPDOWN_SYMBOL);
        once->setClickListener([](u64 keys) {
            if (!(keys & KEY_A))
                return false;
            tsl::changeTo<ChooseGui>(store::Mode::Once);
            return true;
        });
        auto* keep = new tsl::elm::ListItem("Keep on the reader", ult::DROPDOWN_SYMBOL);
        keep->setClickListener([](u64 keys) {
            if (!(keys & KEY_A))
                return false;
            tsl::changeTo<ChooseGui>(store::Mode::Keep);
            return true;
        });
        auto* off = new tsl::elm::ListItem("Take off all");
        off->setClickListener([](u64 keys) {
            if (!(keys & KEY_A))
                return false;
            store::takeOffAll();
            g_changed = true;
            return true;
        });
        list->addItem(once);
        list->addItem(keep);
        list->addItem(off);
        list->addItem(new tsl::elm::CategoryHeader("On the reader"));
        list->addItem(figureView(&m_shown, [this] { return m_caption; }, "Nothing"), Picture + 16);
        load();
        frame->setContent(list);
        return frame;
    }

    bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState& touch, HidAnalogStickState left,
                     HidAnalogStickState right) override {
        (void)touch, (void)left, (void)right;
        if (shotKey(keysDown, keysHeld))
            return true;
        if (keysDown & KEY_X) {
            tsl::changeTo<SettingsGui>();
            return true;
        }
        return false;
    }

    void update() override {
        g_toMain = false;
        footer(Footer::Main);
        // Once a second: the module may have read the figure.
        if (++m_frames >= 60) {
            m_frames = 0;
            store::refresh();
            g_changed = true; // (and the owner, which a game may have just copied)
        }
        if (g_changed)
            load();
    }

private:
    void load() {
        g_changed = false;
        const auto staged = store::staged();
        m_shown.set(staged.figure);
        switch (staged.mode) {
            case store::Mode::None: m_caption = ""; break;
            case store::Mode::Once:
                m_caption = staged.figure.empty() ? "once.bin, put there by hand" : "Scan once: scan it now";
                break;
            case store::Mode::Keep:
                m_caption = staged.figure.empty() ? "active.bin, put there by hand" : "Stays until taken off";
                break;
        }
    }

    Shown m_shown;
    std::string m_caption;
    u32 m_frames = 0;
};

class Kaiibo : public tsl::Overlay {
public:
    void initServices() override {}
    void exitServices() override {}
    std::unique_ptr<tsl::Gui> loadInitialGui() override { return initially<MainGui>(); }
};

} // namespace

int main(int argc, char** argv) { return tsl::loop<Kaiibo>(argc, argv); }
