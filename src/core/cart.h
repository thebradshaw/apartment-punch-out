#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace apo {

// The game versions this project supports. Players supply their own ROM file;
// the project never ships game data.
enum class GameVersion { Unknown, PunchOutUSA, MikeTysonRev1, GoldEdition };

const char* version_name(GameVersion v);
GameVersion version_from_sha1(const std::string& sha1);

struct Cartridge {
  int mapper = 0;
  bool vertical_mirroring = false;
  std::vector<uint8_t> prg;  // program ROM
  std::vector<uint8_t> chr;  // character (graphics) ROM
  std::string sha1;          // SHA-1 of PRG+CHR, header excluded
  GameVersion version = GameVersion::Unknown;
};

// Loads an iNES / NES 2.0 file. Returns false and fills err on failure.
bool load_cartridge(const std::string& path, Cartridge& out, std::string& err);

}  // namespace apo
