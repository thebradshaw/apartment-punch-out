#pragma once
#include <string>

#include "core/cart.h"

namespace apo {

enum class Filter { None = 0, Scanlines = 1, Crt = 2 };
enum class PixelAspect { Square = 0, Tv = 1 };  // Tv = 8:7, as on a CRT

struct Settings {
  // One ROM path per supported version; the launcher picks between them.
  std::string rom_usa, rom_tyson, rom_gold;
  GameVersion game = GameVersion::MikeTysonRev1;

  bool widescreen = true;
  PixelAspect aspect = PixelAspect::Tv;
  Filter filter = Filter::None;
  bool border = false;
  int run_ahead = 1;     // frames, 0-2
  bool vsync = true;
  bool fullscreen = false;

  std::string& rom_for(GameVersion v);
  const std::string& rom_for(GameVersion v) const;

  void load();
  void save() const;
};

}  // namespace apo
