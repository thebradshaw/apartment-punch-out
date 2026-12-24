#include "app/career.h"

#include <cstring>
#include <fstream>

namespace apo {

namespace {
// File: magic, checksum of the rest, size of the turn data, turn data, machine.
constexpr char kMagic[8] = {'A', 'P', 'O', 'C', 'A', 'R', '0', '1'};
constexpr size_t kHead = sizeof kMagic + 5;
constexpr int kEvery = 60;  // frames between captures

uint32_t checksum(const uint8_t* p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
  return h;
}
}  // namespace

std::filesystem::path CareerSave::file(GameVersion v, bool two_players) const {
  const char* game = v == GameVersion::PunchOutUSA ? "punch-out-usa" : v == GameVersion::GoldEdition ? "gold-edition" : "mike-tyson";
  return dir_ / (std::string(game) + (two_players ? "-two-players.career" : "-one-player.career"));
}

bool CareerSave::read(const std::filesystem::path& p, TurnTracker& turns, std::vector<uint8_t>& machine, std::string& err) {
  std::ifstream f(p, std::ios::binary);
  if (!f) { err = "There is no saved career."; return false; }
  const std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {});
  err = "The saved career is damaged.";
  if (d.size() < kHead || std::memcmp(d.data(), kMagic, sizeof kMagic) != 0) return false;
  uint32_t sum = 0;
  for (int i = 0; i < 4; ++i) sum |= uint32_t(d[sizeof kMagic + size_t(i)]) << (8 * i);
  if (sum != checksum(d.data() + kHead - 1, d.size() - kHead + 1)) return false;
  const size_t n = d[kHead - 1];
  if (d.size() < kHead + n) return false;
  try {
    Archive a(std::vector<uint8_t>(d.begin() + kHead, d.begin() + long(kHead + n)));
    turns.serialize(a);
  } catch (const std::exception&) {
    return false;
  }
  machine.assign(d.begin() + long(kHead + n), d.end());
  if (!Nes::readable(machine)) { err = "The saved career is from another version of this program."; return false; }
  err.clear();
  return true;
}

CareerSave::Info CareerSave::peek(GameVersion v, bool two_players) const {
  Info i;
  TurnTracker t;
  std::vector<uint8_t> machine;
  std::string err;
  if (!read(file(v, two_players), t, machine, err) || t.two_players() != two_players) return i;
  i.found = true;
  i.wins = t.wins();
  i.losses = t.losses();
  i.mode = t.mode();
  i.player = t.player();
  return i;
}

bool CareerSave::resume(Nes& nes, TurnTracker& turns, bool two_players, std::string& err) {
  TurnTracker t;
  std::vector<uint8_t> machine;
  if (!read(file(nes.cart().version, two_players), t, machine, err)) return false;
  if (!nes.load_bytes(machine, true, err)) return false;
  turns = t;
  return true;
}

void CareerSave::begin(GameVersion v, bool two_players, bool resumed, const TurnTracker& turns) {
  path_ = file(v, two_players);
  keeping_ = true;
  started_ = resumed;
  fighting_ = dirty_ = due_ = false;
  record_ = turns.record();
  since_ = 0;
  pending_.clear();
}

void CareerSave::frame(Nes& nes, const TurnTracker& turns) {
  if (!keeping_) return;
  const int before = record_;
  record_ = turns.record();
  if (record_ == 0 && before > 0) {
    // Game over: the game has wiped the record.
    std::error_code ec;
    if (started_) std::filesystem::remove(path_, ec);
    started_ = dirty_ = due_ = false;
    pending_.clear();
    return;
  }
  if (record_ != before) due_ = true;

  const bool fighting = !turns.between_fights();
  if (fighting && !fighting_) {
    started_ = true;
    write();
  }
  fighting_ = fighting;
  if (!fighting && ++since_ >= kEvery) {
    capture(nes, turns);
    if (due_) write();
  }
}

void CareerSave::capture(Nes& nes, const TurnTracker& turns) {
  since_ = 0;
  Archive t(false);
  TurnTracker copy = turns;
  copy.serialize(t);
  const std::vector<uint8_t> machine = nes.save_bytes(true);
  const std::vector<uint8_t>& turn_bytes = t.data();
  pending_ = std::vector<uint8_t>(kHead + turn_bytes.size() + machine.size());
  std::memcpy(pending_.data(), kMagic, sizeof kMagic);
  pending_[kHead - 1] = uint8_t(turn_bytes.size());
  std::memcpy(pending_.data() + kHead, turn_bytes.data(), turn_bytes.size());
  std::memcpy(pending_.data() + kHead + turn_bytes.size(), machine.data(), machine.size());
  const uint32_t sum = checksum(pending_.data() + kHead - 1, pending_.size() - kHead + 1);
  for (int i = 0; i < 4; ++i) pending_[sizeof kMagic + size_t(i)] = uint8_t(sum >> (8 * i));
  dirty_ = true;
}

void CareerSave::write() {
  if (!started_ || !dirty_) return;
  dirty_ = due_ = false;
  std::error_code ec;
  std::filesystem::create_directories(dir_, ec);
  // Written beside the old save and then swapped in, so that a crash or a
  // power cut never leaves half a file.
  std::filesystem::path fresh = path_;
  fresh += ".new";
  {
    std::ofstream f(fresh, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(pending_.data()), std::streamsize(pending_.size()));
    f.close();
    if (!f) { std::filesystem::remove(fresh, ec); return; }
  }
  std::filesystem::rename(fresh, path_, ec);
}

void CareerSave::end() {
  if (keeping_) write();
  keeping_ = started_ = false;
}

}  // namespace apo
