#include "core/cart.h"

#include <fstream>
#include <iterator>

#include "core/sha1.h"

namespace apo {

namespace {
// SHA-1 of the ROM contents after the 16-byte header, as identified by
// No-Intro dumps. Only used to recognise which version the player supplied.
struct KnownRom { const char* sha1; GameVersion version; };
constexpr KnownRom kKnown[] = {
    {"fa6222e73f910010b9cacf023d575e7e7b94e84a", GameVersion::PunchOutUSA},
    {"b6f6bd9d78cdd264a117d4b647aee3309993e9a9", GameVersion::MikeTysonRev1},
    {"a4346a6d83a148933879f7a6a2cf67c1979704ee", GameVersion::GoldEdition},
};
}  // namespace

const char* version_name(GameVersion v) {
  switch (v) {
    case GameVersion::PunchOutUSA: return "Punch-Out!! featuring Mr. Dream (USA)";
    case GameVersion::MikeTysonRev1: return "Mike Tyson's Punch-Out!! (Rev 1)";
    case GameVersion::GoldEdition: return "Punch-Out!! Gold Edition (Japan)";
    default: return "Unknown ROM";
  }
}

GameVersion version_from_sha1(const std::string& sha1) {
  for (const auto& k : kKnown)
    if (sha1 == k.sha1) return k.version;
  return GameVersion::Unknown;
}

bool load_cartridge(const std::string& path, Cartridge& out, std::string& err) {
  std::ifstream f(path, std::ios::binary);
  if (!f) { err = "Cannot open " + path; return false; }
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), {});
  if (data.size() < 16 || data[0] != 'N' || data[1] != 'E' || data[2] != 'S' || data[3] != 0x1A) {
    err = "Not an iNES file";
    return false;
  }
  size_t prg_size = size_t(data[4]) * 16384;
  size_t chr_size = size_t(data[5]) * 8192;
  bool trainer = data[6] & 0x04;
  size_t off = 16 + (trainer ? 512 : 0);
  if (data.size() < off + prg_size + chr_size) { err = "File is truncated"; return false; }

  out.mapper = (data[6] >> 4) | (data[7] & 0xF0);
  out.vertical_mirroring = data[6] & 0x01;
  out.prg.assign(data.begin() + off, data.begin() + off + prg_size);
  out.chr.assign(data.begin() + off + prg_size, data.begin() + off + prg_size + chr_size);
  out.sha1 = sha1_hex(data.data() + off, prg_size + chr_size);
  out.version = version_from_sha1(out.sha1);

  // Dumps of the Gold cartridge are often labelled mapper 10 (MMC4), but the
  // board has an MMC2: its reset vector is only code under MMC2 banking.
  if (out.version == GameVersion::GoldEdition) out.mapper = 9;

  if (out.mapper != 9 && out.mapper != 10) {
    err = "Unsupported mapper " + std::to_string(out.mapper) + " (expected MMC2 or MMC4)";
    return false;
  }
  return true;
}

}  // namespace apo
