#include "icons.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace hyprplane::icons {

    namespace {

        std::string lower(std::string s) {
            std::ranges::transform(s, s.begin(), [](unsigned char c) { return std::tolower(c); });
            return s;
        }

        std::string readFile(const fs::path& path) {
            std::ifstream     in(path);
            std::stringstream ss;
            ss << in.rdbuf();
            return ss.str();
        }

        // A key's value in the first group of an ini-style file, or in a named one.
        std::optional<std::string> iniValue(const std::string& content, const std::string& group, const std::string& key) {
            std::istringstream in(content);
            std::string        line, current;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.starts_with('[')) {
                    current = line;
                    continue;
                }
                if (current != "[" + group + "]")
                    continue;
                const auto EQ = line.find('=');
                if (EQ == std::string::npos)
                    continue;
                std::string k = line.substr(0, EQ);
                while (!k.empty() && std::isspace((unsigned char)k.back()))
                    k.pop_back();
                if (k != key)
                    continue;
                std::string v = line.substr(EQ + 1);
                while (!v.empty() && std::isspace((unsigned char)v.front()))
                    v.erase(v.begin());
                return v;
            }
            return std::nullopt;
        }

        std::vector<std::string> split(const std::string& s, char by) {
            std::vector<std::string> out;
            std::string              part;
            std::istringstream       in(s);
            while (std::getline(in, part, by))
                if (!part.empty())
                    out.push_back(part);
            return out;
        }

        std::vector<std::string> iconRoots(const SSearch& search) {
            std::vector<std::string> roots = search.iconBases;
            for (const auto& dir : search.dataDirs)
                roots.push_back((fs::path(dir) / "icons").string());
            return roots;
        }

        bool isFile(const fs::path& p) {
            std::error_code ec;
            return fs::is_regular_file(p, ec);
        }

    }

    std::optional<std::string> desktopValue(const std::string& content, const std::string& key) {
        return iniValue(content, "Desktop Entry", key);
    }

    int directoryRank(const std::string& directory) {
        const auto PARTS = split(directory, '/');
        bool       apps  = false;
        int        size  = 0;
        bool       scalable = false;
        for (const auto& part : PARTS) {
            if (part.find("symbolic") != std::string::npos)
                return -1;
            if (part.starts_with("apps"))
                apps = true;
            if (part == "scalable")
                scalable = true;
            if (!part.empty() && std::isdigit((unsigned char)part.front()))
                size = std::max(size, std::atoi(part.c_str()));
        }
        if (!apps)
            return -1;
        return scalable ? 100000 : std::max(size, 1);
    }

    std::optional<std::string> iconNameFor(const std::string& windowClass, const std::vector<std::string>& dataDirs) {
        if (windowClass.empty())
            return std::nullopt;
        const auto WANT = lower(windowClass);

        std::vector<fs::path> files;
        for (const auto& dir : dataDirs) {
            std::error_code ec;
            for (const auto& entry : fs::directory_iterator(fs::path(dir) / "applications", ec))
                if (entry.path().extension() == ".desktop")
                    files.push_back(entry.path());
        }

        // The file named after the class first, then StartupWMClass.
        for (const auto& f : files)
            if (lower(f.stem().string()) == WANT)
                if (auto icon = desktopValue(readFile(f), "Icon"))
                    return icon;
        for (const auto& f : files) {
            const auto CONTENT = readFile(f);
            const auto WM      = desktopValue(CONTENT, "StartupWMClass");
            if (WM && lower(*WM) == WANT)
                if (auto icon = desktopValue(CONTENT, "Icon"))
                    return icon;
        }
        return std::nullopt;
    }

    std::optional<std::string> findIcon(const std::string& name, const SSearch& search) {
        if (name.empty())
            return std::nullopt;
        if (name.front() == '/')
            return isFile(name) ? std::optional<std::string>{name} : std::nullopt;

        const auto ROOTS = iconRoots(search);

        // The theme, what it inherits (breadth first), then hicolor.
        std::vector<std::string> themes{search.theme};
        std::set<std::string>    seen{search.theme};
        for (size_t i = 0; i < themes.size(); i++) {
            for (const auto& root : ROOTS) {
                const auto INDEX = fs::path(root) / themes[i] / "index.theme";
                if (!isFile(INDEX))
                    continue;
                if (const auto INHERITS = iniValue(readFile(INDEX), "Icon Theme", "Inherits"))
                    for (const auto& parent : split(*INHERITS, ','))
                        if (seen.insert(parent).second)
                            themes.push_back(parent);
                break;
            }
            if (i + 1 == themes.size() && seen.insert("hicolor").second)
                themes.push_back("hicolor");
        }

        for (const auto& theme : themes) {
            std::optional<std::string> best;
            int                        bestRank = -1;
            for (const auto& root : ROOTS) {
                const auto INDEX = fs::path(root) / theme / "index.theme";
                if (!isFile(INDEX))
                    continue;
                const auto DIRS = iniValue(readFile(INDEX), "Icon Theme", "Directories");
                if (!DIRS)
                    continue;
                for (const auto& dir : split(*DIRS, ',')) {
                    const int RANK = directoryRank(dir);
                    if (RANK < 0)
                        continue;
                    for (const char* ext : {".svg", ".png"}) {
                        const auto PATH = fs::path(root) / theme / dir / (name + ext);
                        // A tie goes to svg, which comes first.
                        if (RANK > bestRank && isFile(PATH)) {
                            best     = PATH.string();
                            bestRank = RANK;
                        }
                    }
                }
            }
            if (best)
                return best;
        }

        for (const auto& dir : search.dataDirs)
            for (const char* ext : {".svg", ".png"})
                if (const auto PATH = fs::path(dir) / "pixmaps" / (name + ext); isFile(PATH))
                    return PATH.string();
        return std::nullopt;
    }

    std::optional<std::string> iconFor(const std::string& windowClass, const SSearch& search) {
        if (const auto NAME = iconNameFor(windowClass, search.dataDirs))
            if (auto path = findIcon(*NAME, search))
                return path;
        return findIcon(windowClass, search);
    }

    SSearch fromEnvironment() {
        SSearch     s;
        const char* HOME = std::getenv("HOME");
        const auto  ENV  = [](const char* name) { const char* v = std::getenv(name); return v && *v ? std::string{v} : std::string{}; };

        const auto DATA_HOME = ENV("XDG_DATA_HOME");
        s.dataDirs.push_back(!DATA_HOME.empty() ? DATA_HOME : std::string{HOME ? HOME : ""} + "/.local/share");
        const auto DATA_DIRS = ENV("XDG_DATA_DIRS");
        for (const auto& d : split(DATA_DIRS.empty() ? "/usr/local/share:/usr/share" : DATA_DIRS, ':'))
            s.dataDirs.push_back(d);
        for (const std::string extra : {std::string{HOME ? HOME : ""} + "/.local/share/flatpak/exports/share", std::string{"/var/lib/flatpak/exports/share"}})
            if (std::ranges::find(s.dataDirs, extra) == s.dataDirs.end())
                s.dataDirs.push_back(extra);

        if (HOME)
            s.iconBases.push_back(std::string{HOME} + "/.icons");

        for (const char* gtk : {"/.config/gtk-3.0/settings.ini", "/.config/gtk-4.0/settings.ini"}) {
            if (!HOME)
                break;
            if (const auto THEME = iniValue(readFile(std::string{HOME} + gtk), "Settings", "gtk-icon-theme-name"); THEME && !THEME->empty()) {
                s.theme = *THEME;
                break;
            }
        }
        return s;
    }

}
