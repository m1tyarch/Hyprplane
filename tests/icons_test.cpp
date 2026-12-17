// Tests for finding an app's icon: class -> .desktop -> Icon= -> file in the
// icon theme, its parents and hicolor, as the freedesktop icon spec lays out.

#include "../src/icons.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <unistd.h>

using namespace hyprplane::icons;
namespace fs = std::filesystem;

static int g_failures = 0;

#define CHECK(expr)                                                                                                                                                                \
    do {                                                                                                                                                                           \
        if (!(expr)) {                                                                                                                                                             \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #expr);                                                                                                            \
            g_failures++;                                                                                                                                                          \
        }                                                                                                                                                                          \
    } while (0)

static void write(const fs::path& p, const std::string& content = "x") {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << content;
}

static void testDesktopValue() {
    const std::string FILE = "[Desktop Entry]\nName=Ghostty\nIcon=com.mitchellh.ghostty\nStartupWMClass=ghostty\n\n[Desktop Action new]\nIcon=other\n";
    CHECK(desktopValue(FILE, "Icon") == std::optional<std::string>{"com.mitchellh.ghostty"});
    CHECK(desktopValue(FILE, "StartupWMClass") == std::optional<std::string>{"ghostty"});
    CHECK(!desktopValue(FILE, "Exec"));
    // Only the main group counts, and localized keys are not the key.
    CHECK(!desktopValue("[Desktop Action x]\nIcon=a\n", "Icon"));
    CHECK(desktopValue("[Desktop Entry]\nIcon[ru]=b\nIcon=a\n", "Icon") == std::optional<std::string>{"a"});
}

static void testDirectoryRank() {
    CHECK(directoryRank("apps/scalable") > directoryRank("256x256/apps"));
    CHECK(directoryRank("256x256/apps") > directoryRank("48x48/apps"));
    CHECK(directoryRank("apps/48") > directoryRank("apps/16"));
    CHECK(directoryRank("apps/symbolic") < 0);
    CHECK(directoryRank("symbolic/apps") < 0);
    CHECK(directoryRank("actions/32") < 0); // only app icons
}

static void testLookup(const fs::path& root) {
    const auto DATA  = root / "share";
    const auto ICONS = DATA / "icons";

    write(DATA / "applications" / "com.example.Term.desktop", "[Desktop Entry]\nIcon=term-icon\n");
    write(DATA / "applications" / "browser.desktop", "[Desktop Entry]\nIcon=browser-icon\nStartupWMClass=Firefox-Like\n");

    write(ICONS / "Fancy" / "index.theme", "[Icon Theme]\nInherits=Base\nDirectories=apps/16,apps/scalable,apps/symbolic\n");
    write(ICONS / "Fancy" / "apps" / "16" / "term-icon.png");
    write(ICONS / "Fancy" / "apps" / "scalable" / "term-icon.svg");
    write(ICONS / "Fancy" / "apps" / "symbolic" / "browser-icon.svg");
    write(ICONS / "Base" / "index.theme", "[Icon Theme]\nDirectories=48x48/apps\n");
    write(ICONS / "hicolor" / "index.theme", "[Icon Theme]\nDirectories=48x48/apps,256x256/apps\n");
    write(ICONS / "hicolor" / "48x48" / "apps" / "browser-icon.png");
    write(ICONS / "hicolor" / "256x256" / "apps" / "browser-icon.png");
    write(DATA / "pixmaps" / "old-icon.png");

    SSearch search;
    search.dataDirs = {DATA.string()};
    search.theme    = "Fancy";

    // By .desktop file name, case aside.
    CHECK(iconNameFor("com.example.term", search.dataDirs) == std::optional<std::string>{"term-icon"});
    // By StartupWMClass.
    CHECK(iconNameFor("firefox-like", search.dataDirs) == std::optional<std::string>{"browser-icon"});
    CHECK(!iconNameFor("unknown", search.dataDirs));

    // Scalable beats a small bitmap in the same theme.
    CHECK(findIcon("term-icon", search) == std::optional<std::string>{(ICONS / "Fancy" / "apps" / "scalable" / "term-icon.svg").string()});
    // Symbolic is skipped; hicolor's biggest wins.
    CHECK(findIcon("browser-icon", search) == std::optional<std::string>{(ICONS / "hicolor" / "256x256" / "apps" / "browser-icon.png").string()});
    // The last resort: pixmaps.
    CHECK(findIcon("old-icon", search) == std::optional<std::string>{(DATA / "pixmaps" / "old-icon.png").string()});
    CHECK(!findIcon("nothing", search));
    // An absolute Icon= path is taken as is.
    CHECK(findIcon((DATA / "pixmaps" / "old-icon.png").string(), search) == std::optional<std::string>{(DATA / "pixmaps" / "old-icon.png").string()});

    // The whole way, class to file.
    CHECK(iconFor("com.example.Term", search) == std::optional<std::string>{(ICONS / "Fancy" / "apps" / "scalable" / "term-icon.svg").string()});
    // No .desktop: the class itself may be an icon name.
    write(ICONS / "hicolor" / "48x48" / "apps" / "bare.png");
    CHECK(iconFor("bare", search) == std::optional<std::string>{(ICONS / "hicolor" / "48x48" / "apps" / "bare.png").string()});
}

int main() {
    testDesktopValue();
    testDirectoryRank();

    const auto ROOT = fs::temp_directory_path() / ("hyprplane-icons-test-" + std::to_string(::getpid()));
    fs::remove_all(ROOT);
    testLookup(ROOT);
    fs::remove_all(ROOT);

    if (g_failures) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("icons: all checks passed\n");
    return 0;
}
