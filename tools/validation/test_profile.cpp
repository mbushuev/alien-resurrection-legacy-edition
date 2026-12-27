#include <SDL3/SDL.h>
#include "identity.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>

extern "C" bool migrate_profile(const char *);
int main(int argc, char **argv) {
    namespace fs = std::filesystem;
    assert(argc == 2);
    char *parent = SDL_GetPrefPath(NULL, "");
    assert(parent && *parent);
    SDL_Log("Profile root %s", parent);
    SDL_free(parent);
    fs::path root = fs::u8path(argv[1]);
    assert(fs::create_directory(root));
    auto src = root / ARLE_PREVIOUS_ID, target = root / ARLE_ID;
    assert(migrate_profile(argv[1]) && !fs::exists(target));
    fs::create_directories(src / "screens");
    for (auto file : {"config.ini","memcard0.mcr","slot-04.state","quicksave.state.bak","screens/file.png"})
        std::ofstream(src/file) << "previous";
    assert(migrate_profile(argv[1]));
    for (auto &file : fs::recursive_directory_iterator(src))
        if (file.is_regular_file())
            assert(fs::file_size(target / file.path().lexically_relative(src)) == 8);
    std::ofstream(target/"config.ini") << "new";
    assert(migrate_profile(argv[1]));
    assert(fs::file_size(target/"config.ini") == 3 && fs::file_size(src/"config.ini") == 8);
}
