#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "app/turns.h"
#include "core/nes.h"
#include "netplay/connection.h"

namespace apo {

// Two players on two computers sharing one career.
//
// Only one player has the controls at a time, so nobody ever waits for the
// network to throw a punch: the player whose turn it is runs the game exactly
// as offline and sends the buttons pressed on each frame. The other computer
// feeds the same buttons to its own copy of the game a moment later, and gets
// the identical fight. Both sides count wins and losses themselves, so they
// agree on the exact frame the controls change hands.
//
// A checksum travels with the buttons. If the copies ever differ, or a player
// joins late or comes back, the whole machine state (about 13 KB) is sent.
class OnlineSession {
 public:
  enum class Status {
    Off,
    Connecting,
    Lobby,    // in the room, game not started
    Playing,
    Failed,   // see error()
  };

  OnlineSession() = default;
  ~OnlineSession() { leave(); }

  // Opens a new room (code() says which) or joins one. `sha1` is the ROM the
  // host plays; a joiner learns it from the host.
  void host(const std::string& url, const std::string& sha1, PlayerMode mode);
  void join(const std::string& url, const std::string& code);
  void leave();

  // Handles network traffic. Call often, in the launcher and in the game.
  void update();

  Status status() const { return status_; }
  const std::string& error() const { return error_; }
  const std::string& code() const { return code_; }
  bool active() const { return status_ != Status::Off && status_ != Status::Failed; }
  bool hosting() const { return host_; }
  int me() const { return me_; }  // 0 = player 1
  bool partner_here() const { return partner_ >= 0; }
  PlayerMode mode() const { return mode_; }
  // ROM the room plays ("" until the host has said).
  const std::string& sha1() const { return sha1_; }

  // The other player has started (or is already playing): start the game too.
  bool should_start() const { return status_ == Status::Lobby && !incoming_ready_.empty(); }

  // Hands over the running game. The host's game becomes the shared one; a
  // joiner's is replaced by it. Both must outlive the session or detach().
  // `resumed`: the host's `turns` already belong to a saved career.
  bool attach(Nes& nes, TurnTracker& turns, std::string& err, bool resumed = false);
  void detach();

  // Before each frame: false = nothing to run yet (waiting for the other
  // player's buttons). Otherwise `use` has the buttons for this frame.
  bool begin_frame(uint8_t local, uint8_t& use);
  void end_frame();
  // The watcher has fallen behind; run another frame right away.
  bool behind() const;

  bool my_turn() const;
  // One line for the screen while something needs saying ("" = all well).
  std::string notice() const;

  // Tests drive their own clock (seconds).
  void set_clock(double (*now)()) { now_ = now; }
  uint32_t frame() const { return frame_; }
  int resyncs() const { return resyncs_; }
  void drop_connection_for_test() { if (conn_) conn_->Close(); }

 private:
  enum Payload : uint8_t { kInfo = 1, kState = 2, kInput = 3, kNeedState = 4, kPing = 5, kFull = 6 };

  void connect(bool create);
  void accept(int id);
  void reset_link();
  void on_message(const std::vector<uint8_t>& m);
  void on_payload(int from, const uint8_t* p, size_t n);
  void on_lost(const std::string& reason);
  void send(int to, const std::vector<uint8_t>& payload);
  void send_info(int to);
  void send_state();
  void flush_inputs();
  bool apply_state(const std::vector<uint8_t>& blob);
  void need_state();
  bool stalled() const;
  uint32_t checksum() const;
  void fail(const std::string& why);

  double (*now_)() = nullptr;
  double now() const;

  Status status_ = Status::Off;
  std::string url_, code_, sha1_, error_;
  PlayerMode mode_ = PlayerMode::SwapEveryFight;
  bool host_ = false;       // opened the room at first
  int me_ = 0;
  std::unique_ptr<netplay::Connection> conn_;
  bool in_room_ = false;
  bool creating_ = false;
  int partner_ = -1;        // the other player's id in the room
  int knocking_ = -1;       // someone else who joined meanwhile
  double knocked_at_ = 0;
  double last_heard_ = 0, last_ping_ = 0;

  // Losing our own connection: keep trying for a while, game on hold.
  bool lost_ = false;
  double lost_at_ = 0, retry_at_ = 0;

  Nes* nes_ = nullptr;
  TurnTracker* turns_ = nullptr;
  uint32_t frame_ = 0;      // frames run since the career was first shared
  uint8_t epoch_ = 0;       // goes up with every state sent; older input is dropped
  bool solo_ = false;       // the other player is gone and we play both turns
  uint8_t last_local_ = 0;
  double wait_since_ = 0;

  // Watching: buttons received and not yet used.
  std::deque<uint8_t> queue_;
  std::map<uint32_t, uint32_t> checks_;  // frame -> checksum before it
  bool rolling_ = false;
  double oldest_ = 0;
  bool awaiting_state_ = false;
  double asked_at_ = 0;
  int resyncs_ = 0;

  // Playing: buttons used and not yet sent.
  std::vector<uint8_t> outgoing_;
  uint32_t outgoing_first_ = 0, outgoing_check_ = 0;

  // A state arriving in pieces.
  std::vector<uint8_t> incoming_, incoming_ready_;
  uint8_t incoming_epoch_ = 0;
};

}  // namespace apo
