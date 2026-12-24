#pragma once
#include <cstdint>

#include "core/archive.h"

namespace apo {

enum class PlayerMode {
  Single = 0,
  SwapEveryFight = 1,  // two players, change over after every win and loss
  SwapOnLoss = 2,      // two players, winner stays on
};

// Decides whose turn it is by watching the career record the game itself
// keeps (wins and losses, two decimal digits each). Rounds, knockdowns and
// draws on the clock don't change the record, so only a finished fight counts.
class TurnTracker {
 public:
  void start(PlayerMode mode) { *this = TurnTracker(); mode_ = mode; }

  // Call once per game frame with the console's work RAM. Returns true on
  // the frame the controls change hands.
  bool update(const uint8_t* ram);

  bool two_players() const { return mode_ != PlayerMode::Single; }
  int player() const { return player_; }  // 0 or 1
  PlayerMode mode() const { return mode_; }
  int wins() const { return wins_; }
  int losses() const { return losses_; }
  // Changes whenever a fight is won or lost.
  int record() const { return wins_ * 100 + losses_; }
  // Between bells: menus, results, the training scene, introductions.
  bool between_fights() const { return !fighting_; }
  // The last fight changed whose turn it is; true until the next bell.
  bool just_switched() const { return switched_; }

  void serialize(Archive& a) {
    a.io(mode_); a.io(player_); a.io(wins_); a.io(losses_); a.io(fighting_); a.io(switched_); a.io(primed_);
    if (a.loading() && (int(mode_) < 0 || int(mode_) > 2 || (player_ & ~1)))
      throw std::runtime_error("turn data is damaged");
  }

 private:
  PlayerMode mode_ = PlayerMode::Single;
  int player_ = 0;
  int wins_ = 0, losses_ = 0;
  bool fighting_ = false;
  bool switched_ = false;
  bool primed_ = false;
};

}  // namespace apo
