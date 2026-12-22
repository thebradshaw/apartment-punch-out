#include "app/turns.h"

namespace apo {

namespace {
constexpr int kPhase = 0x00;       // 1 while a round is on, $F0 and up after it
constexpr int kWins = 0x170;       // tens, then ones
constexpr int kLosses = 0x172;     // tens, then ones
constexpr uint8_t kRoundOn = 0x01, kAfterFight = 0xF0;
}  // namespace

bool TurnTracker::update(const uint8_t* ram) {
  fighting_ = ram[kPhase] == kRoundOn;
  if (fighting_) switched_ = false;
  const int wins = ram[kWins] * 10 + ram[kWins + 1];
  const int losses = ram[kLosses] * 10 + ram[kLosses + 1];
  const bool won = wins == wins_ + 1 && losses == losses_;
  const bool lost = losses == losses_ + 1 && wins == wins_;
  // A pass key also sets the record, but from the menus, not after a fight.
  const bool after_fight = primed_ && ram[kPhase] >= kAfterFight;
  // A new career (record wiped) starts with player 1 again.
  if (wins + losses == 0 && wins_ + losses_ > 0) player_ = 0;
  wins_ = wins;
  losses_ = losses;
  primed_ = true;
  if (!two_players() || !after_fight) return false;
  if (!lost && !(won && mode_ == PlayerMode::SwapEveryFight)) return false;
  player_ ^= 1;
  switched_ = true;
  return true;
}

}  // namespace apo
