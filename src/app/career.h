#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "app/turns.h"
#include "core/nes.h"

namespace apo {

// Keeps the career on disk so it can be continued another day. There is one
// save per game for one player and one for two, written between rounds and
// fights. Leaving in the middle of a round goes back to just before its bell.
// A game over ends the career and removes its save.
class CareerSave {
 public:
  struct Info {
    bool found = false;
    int wins = 0, losses = 0;
    PlayerMode mode = PlayerMode::Single;
    int player = 0;  // whose turn it is, 0 or 1
  };

  // `dir` is where saves are kept; it is created when first needed.
  explicit CareerSave(std::filesystem::path dir) : dir_(std::move(dir)) {}

  Info peek(GameVersion v, bool two_players) const;
  // Puts a saved career into a freshly loaded game.
  bool resume(Nes& nes, TurnTracker& turns, bool two_players, std::string& err);

  // Starts keeping the career being played. Until its first bell nothing is
  // written, so looking at the title screen never loses an older save.
  void begin(GameVersion v, bool two_players, bool resumed, const TurnTracker& turns);
  // After every game frame (the real one, not run-ahead).
  void frame(Nes& nes, const TurnTracker& turns);
  // The game jumped to another moment (F8), so the record may have too.
  void jumped(const TurnTracker& turns) { record_ = turns.record(); }
  // Writes what is pending and stops keeping it.
  void end();

 private:
  std::filesystem::path file(GameVersion v, bool two_players) const;
  static bool read(const std::filesystem::path& p, TurnTracker& turns, std::vector<uint8_t>& machine, std::string& err);
  void capture(Nes& nes, const TurnTracker& turns);
  void write();

  std::filesystem::path dir_, path_;
  bool keeping_ = false;   // between begin() and end()
  bool started_ = false;   // this career has had a bell, or was continued
  bool fighting_ = false;
  bool dirty_ = false;     // pending_ is newer than the file
  bool due_ = false;       // write at the next capture
  int record_ = 0;
  int since_ = 0;          // frames since the last capture
  std::vector<uint8_t> pending_;
};

}  // namespace apo
