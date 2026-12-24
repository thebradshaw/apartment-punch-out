#include "app/online.h"

#include <algorithm>
#include <chrono>
#include <random>

#include "netplay/protocol.h"

namespace apo {

namespace {
using netplay::Reader;
using netplay::Writer;

constexpr const char* kGame = "apartment-punch-out";
constexpr const char* kBuild = "1";       // raise when the messages below change
constexpr size_t kChunk = 12 * 1024;      // the relay takes messages up to 16 KB
constexpr size_t kMaxState = 256 * 1024;
constexpr size_t kBatch = 3;              // frames per input message
constexpr size_t kStartBuffer = 5;        // frames kept in hand while watching
constexpr size_t kBehind = 14;
constexpr double kStall = 5, kRetryFor = 30, kRetryEvery = 2;

// The relay wants a different name for everyone in a room; nobody sees it.
std::string random_name() {
  static std::mt19937 rng{std::random_device{}()};
  return "p" + std::to_string(rng());
}
}  // namespace

double OnlineSession::now() const {
  if (now_) return now_();
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void OnlineSession::host(const std::string& url, const std::string& sha1, PlayerMode mode) {
  leave();
  url_ = url;
  sha1_ = sha1;
  mode_ = mode == PlayerMode::Single ? PlayerMode::SwapEveryFight : mode;
  host_ = true;
  me_ = 0;
  code_ = netplay::NewRoomCode();
  status_ = Status::Connecting;
  connect(true);
}

void OnlineSession::join(const std::string& url, const std::string& code) {
  leave();
  url_ = url;
  host_ = false;
  me_ = 1;
  code_ = netplay::CleanRoomCode(code);
  status_ = Status::Connecting;
  connect(false);
}

void OnlineSession::leave() {
  // Close() sends what is queued only on a best effort; the relay tells the
  // other player that we left.
  double (*clock)() = now_;
  conn_.reset();
  status_ = Status::Off;
  url_.clear(); code_.clear(); sha1_.clear(); error_.clear();
  host_ = false;
  lost_ = false;
  nes_ = nullptr;
  turns_ = nullptr;
  frame_ = 0;
  epoch_ = 0;
  solo_ = false;
  resyncs_ = 0;
  reset_link();
  now_ = clock;
}

void OnlineSession::reset_link() {
  in_room_ = false;
  partner_ = -1;
  knocking_ = -1;
  queue_.clear();
  checks_.clear();
  rolling_ = false;
  awaiting_state_ = false;
  outgoing_.clear();
  incoming_.clear();
  incoming_ready_.clear();
}

void OnlineSession::connect(bool create) {
  reset_link();
  creating_ = create;
  conn_ = netplay::Connection::Open(url_);
}

void OnlineSession::fail(const std::string& why) {
  conn_.reset();
  reset_link();
  status_ = Status::Failed;
  error_ = why;
}

void OnlineSession::send(int to, const std::vector<uint8_t>& payload) {
  if (!conn_ || !in_room_ || to < 0) return;
  Writer w;
  w.u8(uint8_t(netplay::Msg::Send)).u8(uint8_t(to)).bytes(payload.data(), payload.size());
  conn_->Send(std::move(w.b));
}

void OnlineSession::send_info(int to) {
  Writer w;
  w.u8(kInfo).str(sha1_).u8(uint8_t(mode_));
  send(to, w.b);
}

void OnlineSession::update() {
  if (!active()) return;
  netplay::Event e;
  while (conn_ && conn_->Poll(e)) {
    if (e.kind == netplay::Event::Connected) {
      netplay::Hello h;
      h.create = creating_;
      h.room = code_;
      h.name = random_name();
      h.game = kGame;
      h.build = kBuild;
      conn_->Send(netplay::EncodeHello(h));
    } else if (e.kind == netplay::Event::Message) {
      on_message(e.data);
    } else {
      on_lost(e.reason);
      break;
    }
    if (!active()) return;
  }

  const double t = now();
  if (lost_ && !conn_ && t >= retry_at_) {
    if (t - lost_at_ > kRetryFor) lost_ = false, solo_ = true;
    else connect(false);
  }
  if (knocking_ >= 0) {
    if (stalled()) accept(knocking_);
    else if (t - knocked_at_ > kStall + 3) { send(knocking_, {kFull}); knocking_ = -1; }
  }
  if (in_room_ && partner_ >= 0) {
    if (t - last_ping_ > 1) { last_ping_ = t; send(partner_, {kPing}); }
    if (awaiting_state_ && t - asked_at_ > 5) need_state();
  }
}

void OnlineSession::accept(int id) {
  partner_ = id;
  knocking_ = -1;
  last_heard_ = now();
  send_info(id);
  if (status_ == Status::Playing) { solo_ = false; send_state(); }
}

void OnlineSession::on_lost(const std::string& reason) {
  conn_.reset();
  reset_link();
  if (status_ != Status::Playing) {
    fail(reason.empty() ? "The connection closed." : reason);
    return;
  }
  if (solo_ && !lost_) return;  // already carrying on alone
  if (!lost_) { lost_ = true; lost_at_ = now(); }
  retry_at_ = now() + kRetryEvery;
}

void OnlineSession::on_message(const std::vector<uint8_t>& m) {
  Reader r(m);
  switch (netplay::Msg(r.u8())) {
    case netplay::Msg::Welcome: {
      r.u8();  // our id
      const int others = r.u8();
      in_room_ = true;
      creating_ = false;
      last_heard_ = last_ping_ = now();
      if (status_ == Status::Connecting) status_ = Status::Lobby;
      // The players already here speak first (kInfo, then kState). When we
      // come back to a room somebody kept, their game is the one that counts.
      if (lost_ && others > 0) { awaiting_state_ = true; asked_at_ = now(); }
      lost_ = false;
      return;
    }
    case netplay::Msg::Error: {
      const auto code = netplay::ErrorCode(r.u8());
      if (lost_) {
        // Everyone was gone and the room closed: open it again.
        conn_.reset();
        if (code == netplay::ErrorCode::NoRoom) connect(true);
        else retry_at_ = now() + kRetryEvery;
        return;
      }
      switch (code) {
        case netplay::ErrorCode::NoRoom: fail("No game with that code is open. Check the code with your friend."); return;
        case netplay::ErrorCode::RoomFull: fail("That game already has two players."); return;
        case netplay::ErrorCode::WrongGame: fail("That code belongs to a different game."); return;
        case netplay::ErrorCode::WrongBuild: fail("Your friend has a different version of this program. Update both."); return;
        case netplay::ErrorCode::WrongVersion: fail("The online server has changed. Update this program."); return;
        case netplay::ErrorCode::RoomExists: code_ = netplay::NewRoomCode(); connect(true); return;
        default: fail("The online server refused the connection."); return;
      }
    }
    case netplay::Msg::Joined: {
      const int id = r.u8();
      if (partner_ < 0) { accept(id); return; }
      // Either a stranger, or the other player back on a new connection
      // before the relay has noticed the old one is dead. Wait and see.
      knocking_ = id;
      knocked_at_ = now();
      return;
    }
    case netplay::Msg::Left:
    {
      const int id = r.u8();
      if (id == knocking_) knocking_ = -1;
      if (id != partner_) return;
      partner_ = -1;
      if (knocking_ >= 0) { accept(knocking_); return; }
      if (status_ == Status::Lobby && !host_) fail("Your friend closed the game.");
      return;
    }
    case netplay::Msg::Recv: {
      const int from = r.u8();
      if (r.ok && r.left() > 0) on_payload(from, m.data() + r.at, r.left());
      return;
    }
    default: return;
  }
}

void OnlineSession::on_payload(int from, const uint8_t* p, size_t n) {
  Reader r(p, n);
  const uint8_t type = r.u8();
  if (type == kFull) {
    if (partner_ < 0 && status_ == Status::Lobby && !host_) fail("That game already has two players.");
    return;
  }
  // The first to introduce themselves is the other player.
  if (type == kInfo && partner_ < 0) partner_ = from;
  if (from != partner_) return;

  // Back after a silence during which we played on alone: share our game.
  const bool returned = solo_ && status_ == Status::Playing;
  last_heard_ = now();
  if (returned) { solo_ = false; send_state(); return; }

  switch (type) {
    case kInfo: {
      const std::string sha1 = r.str();
      const int mode = r.u8();
      if (!r.ok || mode < 1 || mode > 2) return;
      if (status_ == Status::Lobby && !host_) { sha1_ = sha1; mode_ = PlayerMode(mode); }
      return;
    }
    case kState: {
      const uint8_t epoch = r.u8();
      const uint32_t total = r.u32(), offset = r.u32();
      if (!r.ok || total > kMaxState || offset > total || r.left() > total - offset) return;
      if (offset == 0) { incoming_.clear(); incoming_epoch_ = epoch; }
      if (epoch != incoming_epoch_ || offset != incoming_.size()) return;
      const std::vector<uint8_t> part = r.rest();
      incoming_.insert(incoming_.end(), part.begin(), part.end());
      if (incoming_.size() < total) return;
      std::vector<uint8_t> blob;
      blob.swap(incoming_);
      // If both sides shared their game at once (each had played on alone),
      // player 1's is kept.
      const int newer = int8_t(uint8_t(epoch - epoch_));
      if (nes_ && !awaiting_state_ && (newer < 0 || (newer == 0 && me_ == 0))) return;
      epoch_ = epoch;
      queue_.clear();
      checks_.clear();
      outgoing_.clear();
      rolling_ = false;
      if (nes_) { apply_state(blob); return; }
      frame_ = Reader(blob).u32();
      incoming_ready_ = std::move(blob);  // the launcher starts the game
      return;
    }
    case kInput: {
      const uint8_t epoch = r.u8();
      const uint32_t first = r.u32(), check = r.u32();
      const std::vector<uint8_t> in = r.rest();
      if (!r.ok || epoch != epoch_ || awaiting_state_) return;
      if (!nes_ && incoming_ready_.empty()) return;
      // Until the game is attached, frame_ is the frame the state is for.
      if (first != frame_ + queue_.size() || queue_.size() + in.size() > 60 * 60) { if (nes_) need_state(); return; }
      if (queue_.empty()) oldest_ = now();
      checks_[first] = check;
      queue_.insert(queue_.end(), in.begin(), in.end());
      return;
    }
    case kNeedState:
      if (status_ == Status::Playing) send_state();
      return;
    default: return;
  }
}

uint32_t OnlineSession::checksum() const {
  uint32_t h = 2166136261u;
  const uint8_t* ram = nes_->ram();
  for (int i = 0; i < 0x800; ++i) h = (h ^ ram[i]) * 16777619u;
  return h;
}

// State blob: frame number, which player the receiver is, turns, machine.
void OnlineSession::send_state() {
  if (!nes_ || partner_ < 0) return;
  // The receiver starts over from here, so anything in flight is void.
  epoch_++;
  queue_.clear();
  checks_.clear();
  outgoing_.clear();
  rolling_ = false;
  awaiting_state_ = false;

  Archive turns(false);
  turns_->serialize(turns);
  const std::vector<uint8_t> machine = nes_->save_bytes(true);
  Writer blob;
  blob.u32(frame_).u8(uint8_t(me_ ^ 1)).u8(uint8_t(turns.data().size()));
  blob.bytes(turns.data().data(), turns.data().size());
  blob.bytes(machine.data(), machine.size());
  for (size_t at = 0; at < blob.b.size(); at += kChunk) {
    Writer w;
    w.u8(kState).u8(epoch_).u32(uint32_t(blob.b.size())).u32(uint32_t(at));
    w.bytes(blob.b.data() + at, std::min(kChunk, blob.b.size() - at));
    send(partner_, w.b);
  }
}

bool OnlineSession::apply_state(const std::vector<uint8_t>& blob) {
  Reader r(blob);
  const uint32_t frame = r.u32();
  const uint8_t me = r.u8();
  const size_t n = r.u8();
  if (!r.ok || me > 1 || r.left() < n) return false;
  const std::vector<uint8_t> turn_bytes(blob.begin() + long(r.at), blob.begin() + long(r.at + n));
  const std::vector<uint8_t> machine(blob.begin() + long(r.at + n), blob.end());
  TurnTracker turns;
  std::string err;
  try {
    Archive a(turn_bytes);
    turns.serialize(a);
  } catch (const std::exception&) {
    return false;
  }
  if (!nes_->load_bytes(machine, true, err)) return false;
  *turns_ = turns;
  frame_ = frame;
  me_ = me;
  awaiting_state_ = false;
  solo_ = false;
  wait_since_ = now();
  return true;
}

void OnlineSession::need_state() {
  awaiting_state_ = true;
  asked_at_ = now();
  resyncs_++;
  queue_.clear();
  checks_.clear();
  send(partner_, {kNeedState});
}

bool OnlineSession::attach(Nes& nes, TurnTracker& turns, std::string& err, bool resumed) {
  nes_ = &nes;
  turns_ = &turns;
  wait_since_ = now();
  if (!host_) {
    std::vector<uint8_t> blob;
    blob.swap(incoming_ready_);
    if (!apply_state(blob)) { err = "The game sent by your friend could not be read."; fail(err); return false; }
    status_ = Status::Playing;
    return true;
  }
  frame_ = 0;
  if (!resumed) turns.start(mode_);
  status_ = Status::Playing;
  send_state();
  return true;
}

void OnlineSession::detach() {
  nes_ = nullptr;
  turns_ = nullptr;
}

bool OnlineSession::stalled() const { return partner_ < 0 || now() - last_heard_ > kStall; }

bool OnlineSession::my_turn() const { return solo_ || (turns_ && turns_->player() == me_); }

bool OnlineSession::begin_frame(uint8_t local, uint8_t& use) {
  const bool start_pressed = (local & kStart) && !(last_local_ & kStart);
  last_local_ = local;
  if (status_ != Status::Playing || !nes_) return false;

  if (lost_) {
    if (!start_pressed) return false;
    lost_ = false;  // stop trying and play on alone
    conn_.reset();
    solo_ = true;
  }
  if (awaiting_state_) {
    if (!stalled() || now() - asked_at_ < 2 * kStall) return false;
    awaiting_state_ = false;
  }

  if (my_turn()) {
    if (outgoing_.empty()) { outgoing_first_ = frame_; outgoing_check_ = checksum(); }
    use = local;
    if (!solo_ && partner_ >= 0) outgoing_.push_back(use);
    return true;
  }

  // Watching. Keep a few frames in hand so the picture stays smooth.
  if (queue_.empty()) {
    if (rolling_) wait_since_ = now();
    rolling_ = false;
    if (stalled() && start_pressed) {
      solo_ = true;
      use = 0;  // this press meant "take over", not a button in the game
      return true;
    }
    return false;
  }
  if (!rolling_ && queue_.size() < kStartBuffer && now() - oldest_ < 0.15) return false;
  rolling_ = true;
  if (auto c = checks_.find(frame_); c != checks_.end()) {
    const bool same = c->second == checksum();
    checks_.erase(checks_.begin(), std::next(c));
    if (!same) { need_state(); return false; }
  }
  use = queue_.front();
  queue_.pop_front();
  return true;
}

void OnlineSession::end_frame() {
  frame_++;
  if (outgoing_.empty()) return;
  // Send early when the controls have just changed hands: the other player
  // cannot start before these arrive.
  if (outgoing_.size() >= kBatch || !my_turn()) flush_inputs();
}

void OnlineSession::flush_inputs() {
  Writer w;
  w.u8(kInput).u8(epoch_).u32(outgoing_first_).u32(outgoing_check_).bytes(outgoing_.data(), outgoing_.size());
  send(partner_, w.b);
  outgoing_.clear();
}

bool OnlineSession::behind() const { return status_ == Status::Playing && !my_turn() && queue_.size() > kBehind; }

std::string OnlineSession::notice() const {
  if (status_ != Status::Playing) return "";
  const std::string other = "PLAYER " + std::to_string((me_ ^ 1) + 1);
  if (lost_) return "CONNECTION LOST, RECONNECTING. START: PLAY ON ALONE";
  if (solo_ && !conn_) return "PLAYING ALONE, CONNECTION LOST";
  if (partner_ < 0) {
    if (my_turn()) return "WAITING FOR " + other + " TO JOIN: CODE " + code_;
    return other + " IS AWAY. START: PLAY ON   CODE " + code_;
  }
  if (awaiting_state_) return "CATCHING UP...";
  if (my_turn() || rolling_ || now() - wait_since_ < 1.5) return "";
  return stalled() ? other + " IS NOT RESPONDING. START: PLAY ON" : "WAITING FOR " + other;
}

}  // namespace apo
