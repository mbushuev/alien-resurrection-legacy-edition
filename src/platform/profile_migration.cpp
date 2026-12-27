// Publish a complete copy in one rename. The old build remains usable.
// SDL_GetPrefPath creates its argument, so ask for the parent first.
#include <SDL3/SDL.h>
#include "identity.h"
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;
static bool link_like(const fs::path &p) {
#ifdef _WIN32
    DWORD attrs = GetFileAttributesW(p.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
#endif
    return fs::is_symlink(fs::symlink_status(p));
}

extern "C" bool migrate_profile(const char *parent) {
    fs::path tmp;
    bool created = false;
    try {
        fs::path base = fs::u8path(parent);
        auto old = base / ARLE_PREVIOUS_ID, dest = base / ARLE_ID;
        if (link_like(dest) || fs::exists(dest) || !fs::exists(old)) return true;
        if (link_like(old) || !fs::is_directory(old)) return false;
        tmp = base / (ARLE_ID ".import-" + std::to_string(SDL_GetTicksNS()));
        created = fs::create_directory(tmp);
        if (!created) return false;
        for (auto it = fs::recursive_directory_iterator(old); it != fs::recursive_directory_iterator(); ++it) {
            if (link_like(it->path())) {
                it.disable_recursion_pending();
                continue;
            }
            auto target = tmp / it->path().lexically_relative(old);
            if (it->is_directory()) fs::create_directory(target);
            else if (it->is_regular_file() && it->path().extension() != ".log") {
                fs::copy_file(it->path(), target);
                if (fs::file_size(target) != it->file_size()) throw std::runtime_error("profile file changed");
            }
        }
        if (!fs::exists(dest) && !link_like(dest)) {
            fs::rename(tmp, dest);
            return true;
        }
    } catch (const std::exception &e) {
        SDL_Log("Profile migration: %s", e.what());
    }
    if (created) {
        std::error_code ec;
        fs::remove_all(tmp, ec);
    }
    return false;
}
