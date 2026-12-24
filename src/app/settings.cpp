#include "app/settings.h"

#include <SDL3/SDL.h>

#include <fstream>
#include <sstream>

namespace apo {

namespace {
std::string settings_path() {
  char* dir = SDL_GetPrefPath("ApartmentPunchOut", "ApartmentPunchOut");
  std::string p = dir ? std::string(dir) + "settings.ini" : "settings.ini";
  SDL_free(dir);
  return p;
}
}  // namespace

std::string& Settings::rom_for(GameVersion v) {
  if (v == GameVersion::PunchOutUSA) return rom_usa;
  if (v == GameVersion::GoldEdition) return rom_gold;
  return rom_tyson;
}

const std::string& Settings::rom_for(GameVersion v) const {
  return const_cast<Settings*>(this)->rom_for(v);
}

void Settings::load() {
  std::ifstream f(settings_path());
  std::string line;
  while (std::getline(f, line)) {
    auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    int n = std::atoi(v.c_str());
    if (k == "rom_usa") rom_usa = v;
    else if (k == "rom_tyson") rom_tyson = v;
    else if (k == "rom_gold") rom_gold = v;
    else if (k == "game") game = GameVersion(n);
    else if (k == "players") players = PlayerMode(n < 0 || n > 2 ? 0 : n);
    else if (k == "widescreen") widescreen = n;
    else if (k == "aspect") aspect = PixelAspect(n & 1);
    else if (k == "filter") filter = Filter(n % 3);
    else if (k == "view3d") view3d = n;
    else if (k == "border") border = n;
    else if (k == "run_ahead") run_ahead = n < 0 ? 0 : n > 2 ? 2 : n;
    else if (k == "vsync") vsync = n;
    else if (k == "fullscreen") fullscreen = n;
    else if (k == "punch_xa") punch_xa = n;
    else if (k == "crop_overscan") crop_overscan = n;
    else if (k == "fast_input") fast_input = n;
    else if (k == "server" && !v.empty()) server = v;
  }
  if (game == GameVersion::Unknown) game = GameVersion::MikeTysonRev1;
}

void Settings::save() const {
  std::ofstream f(settings_path());
  f << "rom_usa=" << rom_usa << "\nrom_tyson=" << rom_tyson << "\nrom_gold=" << rom_gold
    << "\ngame=" << int(game) << "\nplayers=" << int(players) << "\nwidescreen=" << widescreen << "\naspect=" << int(aspect)
    << "\nfilter=" << int(filter) << "\nview3d=" << view3d << "\nborder=" << border << "\nrun_ahead=" << run_ahead
    << "\nvsync=" << vsync << "\nfullscreen=" << fullscreen << "\npunch_xa=" << punch_xa
    << "\nfast_input=" << fast_input << "\ncrop_overscan=" << crop_overscan << "\n";
  if (server != kDefaultServer) f << "server=" << server << "\n";
}

}  // namespace apo
