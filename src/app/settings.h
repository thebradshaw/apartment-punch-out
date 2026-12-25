#pragma once
#include <string>

#include "app/turns.h"
#include "core/cart.h"

namespace apo {

enum class Filter { None = 0, Scanlines = 1, Crt = 2 };
enum class PixelAspect { Square = 0, Tv = 1 };  // Tv = 8:7, as on a CRT

struct Settings {
  // One ROM path per supported version; the launcher picks between them.
  std::string rom_usa, rom_tyson, rom_gold;
  GameVersion game = GameVersion::MikeTysonRev1;

  PlayerMode players = PlayerMode::Single;

  bool widescreen = true;
  PixelAspect aspect = PixelAspect::Tv;
  Filter filter = Filter::None;
  bool view3d = false;  // the 3D view (scene3d.h) instead of the flat picture
  bool border = false;
  // Hide the top and bottom 8 lines, as TVs did. Many NES games leave
  // stray tiles there because nobody was expected to see them.
  bool crop_overscan = true;
  int run_ahead = 1;     // frames, 0-2
  bool vsync = true;
  bool fullscreen = false;
  // Xbox-style pads: false = A left punch, B right punch (NES layout);
  // true = X left punch, A right punch.
  bool punch_xa = false;
  // Read controllers through raw input / HIDAPI on their own thread.
  // Applied when the program starts.
  bool fast_input = true;
  // Online play meets at this relay (the one the Excite Truck port uses).
  std::string server = kDefaultServer;
  static constexpr const char* kDefaultServer = "wss://excite-netplay.bradshawyt.workers.dev";

  std::string& rom_for(GameVersion v);
  const std::string& rom_for(GameVersion v) const;

  void load();
  void save() const;
};

}  // namespace apo
