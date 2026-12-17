#pragma once

// Finding an app's icon from its window class, the freedesktop way: the
// class names a .desktop file (by file name or StartupWMClass), whose Icon=
// names an icon, looked up in the icon theme, the themes it inherits from,
// hicolor, and finally pixmaps. Plain files only, no Hyprland, so it is
// tested on its own.

#include <optional>
#include <string>
#include <vector>

namespace hyprplane::icons {

    struct SSearch {
        std::vector<std::string> dataDirs;  // XDG data dirs: */applications, */icons, */pixmaps
        std::vector<std::string> iconBases; // extra icon roots searched first, e.g. ~/.icons
        std::string              theme = "hicolor";
    };

    // The user's data dirs and GTK icon theme.
    SSearch                    fromEnvironment();

    // The icon file for a window class, or nothing.
    std::optional<std::string> iconFor(const std::string& windowClass, const SSearch& search);

    // The steps, exposed for tests.
    std::optional<std::string> iconNameFor(const std::string& windowClass, const std::vector<std::string>& dataDirs);
    std::optional<std::string> findIcon(const std::string& name, const SSearch& search);
    std::optional<std::string> desktopValue(const std::string& content, const std::string& key);
    // How good a theme directory is for an app icon: bigger is better,
    // scalable best; negative if it holds no app icons or only symbolic ones.
    int                        directoryRank(const std::string& directory);

}
