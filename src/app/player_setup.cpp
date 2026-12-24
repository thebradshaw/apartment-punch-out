#include "app/player_setup.h"

#include <algorithm>
#include <cctype>

#include "core/cart.h"

namespace apo {

namespace {
// Room codes never use look-alikes (0/O, 1/I/L).
const std::string kLetters = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";

const char* rule_name(PlayerMode m) {
  return m == PlayerMode::SwapOnLoss ? "only after a loss" : "after every fight";
}

std::string record_text(const CareerSave::Info& i) {
  return std::to_string(i.wins) + (i.wins == 1 ? " win, " : " wins, ") + std::to_string(i.losses) +
         (i.losses == 1 ? " loss" : " losses");
}

std::string pad_name(SDL_JoystickID id) {
  SDL_Gamepad* p = SDL_GetGamepadFromID(id);
  const char* n = p ? SDL_GetGamepadName(p) : nullptr;
  return n ? n : "Controller";
}
}  // namespace

PlayerSetup::Result PlayerSetup::open_single() {
  controls_ = Controls();
  saved_ = careers_.peek(s_.game, false);
  if (!saved_.found) return Result::Start;
  going_online_ = false;
  go(Page::Career);
  return Result::None;
}

void PlayerSetup::open_local() {
  going_online_ = false;
  go(Page::Rule);
}

void PlayerSetup::open_online() {
  going_online_ = true;
  go(Page::Online);
}

void PlayerSetup::go(Page p) {
  page_ = p;
  cursor_ = 0;
  if (p == Page::Online) {
    service_ = Service::Checking;
    probe_ = netplay::Connection::Open(s_.server);
  } else {
    probe_.reset();
  }
  if (p == Page::Rule) {
    saved_ = careers_.peek(s_.game, true);
    resume_ = false;
    cursor_ = !saved_.found && s_.players == PlayerMode::SwapOnLoss ? 1 : 0;
  }
  if (p == Page::Pads) { controls_ = Controls(); claimed_ = 0; }
  if (p == Page::Code) { code_ = "    "; code_at_ = 0; }
}

void PlayerSetup::back() {
  switch (page_) {
    case Page::Online: go(Page::Closed); break;
    case Page::Rule: go(going_online_ ? Page::Online : Page::Closed); break;
    case Page::Pads:
      if (claimed_ > 0) { controls_ = Controls(); claimed_ = 0; }
      else go(Page::Rule);
      break;
    case Page::Host: online_.leave(); go(Page::Rule); break;
    case Page::Join: online_.leave(); go(Page::Code); break;
    default: go(going_online_ ? Page::Online : Page::Closed); break;
  }
}

std::vector<PlayerSetup::Option> PlayerSetup::options() const {
  switch (page_) {
    case Page::Online:
      return {{"Start a game", "You get a 4-letter code to give your friend."},
              {"Join a friend's game", "Type the 4-letter code your friend gives you."}};
    case Page::Career:
      return {{"Continue", record_text(saved_)}, {"New career", "Replaces the saved one at the first bell."}};
    case Page::Rule: {
      std::vector<Option> o = {{"Swap after every fight", "Win or lose, the other player takes the next one."},
                               {"Swap only after a loss", "Keep winning and you keep the gloves."}};
      if (saved_.found) {
        for (Option& n : o) n.title = "New career: s" + n.title.substr(1);
        o.insert(o.begin(), {"Continue your career: " + record_text(saved_),
                             "Player " + std::to_string(saved_.player + 1) + " is up. You swap " + rule_name(saved_.mode) + "."});
      }
      return o;
    }
    case Page::Pads: {
      if (claimed_ == 0) return {};
      if (claimed_ == 1) return {{"Choose again", ""}};
      return {{"Start", ""}, {"Choose again", ""}};
    }
    case Page::Host:
      if (online_.status() != OnlineSession::Status::Lobby) return {{"Cancel", ""}};
      if (online_.partner_here()) return {{"Start", ""}, {"Cancel", ""}};
      return {{"Start now, my friend joins later", ""}, {"Cancel", ""}};
    case Page::Join: return {{"Cancel", ""}};
    case Page::Problem: return {{"OK", ""}};
    default: return {};
  }
}

PlayerSetup::Result PlayerSetup::choose() {
  switch (page_) {
    case Page::Online:
      go(cursor_ == 1 ? Page::Code : Page::Rule);
      return Result::None;
    case Page::Career:
      controls_.resume = cursor_ == 0;
      page_ = Page::Closed;
      return Result::Start;
    case Page::Rule: {
      resume_ = saved_.found && cursor_ == 0;
      s_.players = resume_ ? saved_.mode : cursor_ == (saved_.found ? 2 : 1) ? PlayerMode::SwapOnLoss : PlayerMode::SwapEveryFight;
      s_.save();
      if (!going_online_) { go(Page::Pads); return Result::None; }
      Cartridge cart;
      std::string err;
      if (s_.rom_for(s_.game).empty() || !load_cartridge(s_.rom_for(s_.game), cart, err)) {
        problem("Choose a ROM for this game first.");
        return Result::None;
      }
      online_.host(s_.server, cart.sha1, s_.players);
      go(Page::Host);
      return Result::None;
    }
    case Page::Pads:
      if (claimed_ < 2 || cursor_ == 1) { controls_ = Controls(); claimed_ = 0; cursor_ = 0; return Result::None; }
      if (s_.rom_for(s_.game).empty()) { problem("Choose a ROM for this game first."); return Result::None; }
      controls_.chosen = true;
      controls_.resume = resume_;
      page_ = Page::Closed;
      return Result::Start;
    case Page::Host:
      if (options().size() == 1 || cursor_ == 1) { back(); return Result::None; }
      controls_ = Controls();
      controls_.resume = resume_;
      page_ = Page::Closed;
      return Result::Start;
    case Page::Join: back(); return Result::None;
    case Page::Problem: back(); return Result::None;
    default: return Result::None;
  }
}

// The first press on a controller (or key on the keyboard) takes the next
// free place.
void PlayerSetup::claim(SDL_JoystickID pad) {
  if (claimed_ >= 2) return;
  if (claimed_ == 1 && (pad ? controls_.pad[0] == pad : !controls_.pad[0])) return;
  controls_.pad[claimed_] = pad;
  if (!pad) controls_.keyboard = claimed_;
  claimed_++;
  cursor_ = 0;
}

// Joining: use our own copy of the game the host is playing.
bool PlayerSetup::rom_for_room() {
  const GameVersion v = version_from_sha1(online_.sha1());
  Cartridge cart;
  std::string err;
  if (v != GameVersion::Unknown && !s_.rom_for(v).empty() && load_cartridge(s_.rom_for(v), cart, err) &&
      cart.sha1 == online_.sha1()) {
    s_.game = v;
    return true;
  }
  online_.leave();
  problem(std::string("Your friend is playing ") + version_name(v) + ". Add that ROM, then join again.");
  return false;
}

PlayerSetup::Result PlayerSetup::handle(const SDL_Event& e, int nav) {
  if (page_ == Page::Pads) {
    const bool pad_press = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    const bool key_press = e.type == SDL_EVENT_KEY_DOWN && e.key.scancode != SDL_SCANCODE_ESCAPE && !e.key.repeat;
    const int before = claimed_;
    if (pad_press && e.gbutton.button != SDL_GAMEPAD_BUTTON_EAST) claim(e.gbutton.which);
    else if (key_press) claim(0);
    if (claimed_ != before) return Result::None;  // that press only took a place
  }
  if (page_ == Page::Code) {
    if (e.type == SDL_EVENT_KEY_DOWN) {
      const SDL_Scancode sc = e.key.scancode;
      if (sc == SDL_SCANCODE_BACKSPACE) {
        if (code_[size_t(code_at_)] == ' ' && code_at_ > 0) code_at_--;
        code_[size_t(code_at_)] = ' ';
        return Result::None;
      }
      if (sc == SDL_SCANCODE_V && (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) {
        char* t = SDL_GetClipboardText();
        size_t n = 0;
        for (const char* p = t; p && *p && n < 4; ++p) {
          const char c = char(std::toupper(static_cast<unsigned char>(*p)));
          if (kLetters.find(c) != std::string::npos) code_[n++] = c;
        }
        SDL_free(t);
        code_at_ = int(n < 4 ? n : 3);
        return Result::None;
      }
      // Letters are typed, so WASD and X must not steer here.
      const char c = e.key.key < 128 ? char(std::toupper(int(e.key.key))) : '\0';
      if (c && kLetters.find(c) != std::string::npos) {
        code_[size_t(code_at_)] = c;
        if (code_at_ < 3) code_at_++;
        return Result::None;
      }
      if (sc == SDL_SCANCODE_SPACE) return Result::None;
    }
    auto turn = [&](int dir) {
      char& c = code_[size_t(code_at_)];
      const int n = int(kLetters.size());
      const size_t at = kLetters.find(c);
      c = kLetters[size_t(at == std::string::npos ? (dir > 0 ? 0 : n - 1) : (int(at) + dir + n) % n)];
    };
    switch (nav) {
      case kUp: turn(1); break;
      case kDown: turn(-1); break;
      case kLeft: if (code_at_ > 0) code_at_--; break;
      case kRight: if (code_at_ < 3) code_at_++; break;
      case kBack: back(); break;
      case kOk:
        if (code_.find(' ') != std::string::npos) { code_at_ = int(code_.find(' ')); break; }
        online_.join(s_.server, code_);
        page_ = Page::Join;
        cursor_ = 0;
        break;
      default: break;
    }
    return Result::None;
  }

  const int n = int(options().size());
  if (nav == kUp && n) cursor_ = (cursor_ + n - 1) % n;
  if (nav == kDown && n) cursor_ = (cursor_ + 1) % n;
  if (nav == kBack) back();
  if (nav == kOk && n) return choose();
  return Result::None;
}

PlayerSetup::Result PlayerSetup::tick() {
  online_.update();
  netplay::Event e;
  while (probe_ && probe_->Poll(e)) {
    service_ = e.kind == netplay::Event::Connected ? Service::Ready : Service::Unreachable;
    probe_.reset();
  }
  if (page_ != Page::Host && page_ != Page::Join) return Result::None;
  if (online_.status() == OnlineSession::Status::Failed) { problem(online_.error()); return Result::None; }
  if (page_ == Page::Join) {
    if (!online_.sha1().empty() && s_.game != version_from_sha1(online_.sha1()) && !rom_for_room()) return Result::None;
    if (online_.should_start() && rom_for_room()) { controls_ = Controls(); page_ = Page::Closed; return Result::Start; }
  }
  return Result::None;
}

bool PlayerSetup::point(float x, float y) {
  if (x < 24) return false;
  for (int i = 0; i < opt_n_; ++i)
    if (y >= opt_y_[i] - 5 && y < opt_y_[i] + (page_ == Page::Online || page_ == Page::Rule || page_ == Page::Career ? 25 : 13)) { cursor_ = i; return true; }
  return false;
}

void PlayerSetup::draw(Look& look) {
  using Rgb = Look::Rgb;
  const float cw = look.width(), ch = look.height();
  const Rgb gold = Look::kGold, white = Look::kWhite, grey = Look::kSoft, green = Look::kGood;
  auto text_at = [&](float x, float y, float k, const std::string& t, Rgb c) { look.text(x, y, t, c, k); };
  auto centered = [&](float y, float k, const std::string& t, Rgb c) { look.centered(cw / 2, y, t, c, k); };
  auto box = [&](float x, float y, float bw, float bh, Rgb c, bool fill) { look.box(x, y, bw, bh, c, fill); };
  // Longer messages wrap at spaces.
  auto wrapped = [&](float y, std::string t, Rgb c) {
    const size_t width = size_t((cw - 48) / 8);
    while (!t.empty()) {
      size_t n = t.size();
      if (n > width) { n = t.rfind(' ', width); if (n == std::string::npos) n = width; }
      centered(y, 1, t.substr(0, n), c);
      t.erase(0, n + (n < t.size() ? 1 : 0));
      y += 12;
    }
  };

  // The model for the page or its highlighted choice, large behind the text.
  Model m = Model::None;
  switch (page_) {
    case Page::Career: m = cursor_ == 1 ? Model::Bell : Model::Glove; break;
    case Page::Rule: m = cursor_ == (saved_.found ? 2 : 1) ? Model::Glove : Model::TwoGloves; break;
    case Page::Pads: m = Model::Pad; break;
    case Page::Host: case Page::Join: m = Model::Globe; break;
    case Page::Code: m = Model::Bell; break;
    case Page::Online: m = cursor_ == 1 ? Model::Bell : Model::Globe; break;
    case Page::Problem: m = Model::Door; break;
    default: break;
  }
  if (m != Model::None) look.model(m);

  const std::string dots(size_t(SDL_GetTicks() / 400 % 4), '.');
  std::string title, hint = "Up/Down: move   A/Enter/click: choose   B/Esc: back";
  float y = 84;
  switch (page_) {
    case Page::Online: {
      title = "TWO PLAYERS, ONLINE";
      centered(56, 1, "One shared career, each of you at your own computer.", grey);
      const bool ok = service_ == Service::Ready;
      centered(176, 1, service_ == Service::Checking ? "Checking the online service" + dots
                       : ok ? "Online service: connected" : "Online service: not reachable", ok ? green : service_ == Service::Checking ? grey : Look::kBad);
      if (service_ == Service::Unreachable) centered(190, 1, "Check your internet connection, then open this page again.", grey);
      centered(218, 1, "You both need this program and the same game ROM.", grey);
      centered(230, 1, "There is nothing to set up on your router.", grey);
      break;
    }
    case Page::Career: title = "YOUR CAREER"; break;
    case Page::Rule:
      title = saved_.found ? "YOUR SHARED CAREER" : "WHEN DO YOU SWAP?";
      if (saved_.found) centered(56, 1, "A new career replaces the saved one at its first bell.", grey);
      break;
    case Page::Pads: {
      title = "PICK YOUR CONTROLLERS";
      const float bw = 190, gap = 16, x0 = (cw - 2 * bw - gap) / 2;
      for (int p = 0; p < 2; ++p) {
        const float x = x0 + float(p) * (bw + gap);
        const bool have = p < claimed_, next = p == claimed_;
        const Rgb who = p == 0 ? Rgb{176, 36, 28} : Rgb{0, 110, 70};
        box(x, 64, bw, 62, have ? who : Look::kPanel, true);
        box(x, 64, bw, 62, next ? gold : Look::kDim, false);
        text_at(x + 10, 73, 1, "PLAYER " + std::to_string(p + 1), white);
        std::string a, b;
        if (have) a = controls_.pad[p] ? pad_name(controls_.pad[p]) : "Keyboard", b = "Ready";
        else if (p == 0) a = "Press any button", b = "on your controller";
        else if (claimed_ == 1) a = "Press any button on", b = "another controller";
        else a = "Next";
        text_at(x + 10, 92, 1, a.substr(0, 21), have ? white : next ? gold : grey);
        text_at(x + 10, 106, 1, b, have ? green : next ? gold : grey);
      }
      y = 146;
      if (claimed_ < 2) hint = "Each player needs their own. The keyboard counts as one.   Esc: back";
      break;
    }
    case Page::Code: {
      title = "ENTER YOUR FRIEND'S CODE";
      const float s = 44, gap = 10, x0 = (cw - 4 * s - 3 * gap) / 2;
      for (int i = 0; i < 4; ++i) {
        const float x = x0 + float(i) * (s + gap);
        const bool here = i == code_at_;
        box(x, 80, s, 52, here ? Rgb{30, 86, 134} : Look::kPanel, true);
        box(x, 80, s, 52, here ? gold : Look::kDim, false);
        if (here) { text_at(x + s / 2 - 4, 68, 1, "^", gold); text_at(x + s / 2 - 4, 137, 1, "v", gold); }
        text_at(x + s / 2 - 16, 90, 4, std::string(1, code_[size_t(i)] == ' ' ? '_' : code_[size_t(i)]), white);
      }
      centered(160, 1, code_.find(' ') == std::string::npos ? "Press A or Enter to join" : "Type it, paste it, or use the D-pad", grey);
      hint = "Up/Down: letter   Left/Right: place   A/Enter: join   B/Esc: back";
      break;
    }
    case Page::Host:
      title = "PLAY ONLINE";
      if (online_.status() == OnlineSession::Status::Lobby) {
        centered(58, 1, "Give your friend this code:", grey);
        centered(74, 5, online_.code(), gold);
        centered(124, 1, online_.partner_here() ? "Your friend is here. Ready when you are!" : "Waiting for your friend" + dots,
                 online_.partner_here() ? green : white);
        centered(138, 1, std::string("You are player 1. Swap ") + rule_name(s_.players) + ".", grey);
      } else {
        centered(90, 1, "Getting your code" + dots, white);
      }
      y = 164;
      break;
    case Page::Join:
      title = "JOINING " + online_.code();
      if (online_.partner_here() && !online_.sha1().empty()) {
        centered(72, 1, "You're in! Waiting for your friend to press Start" + dots, green);
        centered(90, 1, version_name(version_from_sha1(online_.sha1())), white);
        centered(104, 1, std::string("You are player 2. Swap ") + rule_name(online_.mode()) + ".", grey);
      } else {
        centered(84, 1, "Connecting" + dots, white);
      }
      y = 140;
      break;
    case Page::Problem:
      title = "THAT DIDN'T WORK";
      wrapped(80, why_, white);
      y = 126;
      break;
    default: break;
  }
  centered(26, 2, title, gold);

  const std::vector<Option> opts = options();
  opt_n_ = int(opts.size());
  if (cursor_ >= opt_n_) cursor_ = opt_n_ ? opt_n_ - 1 : 0;
  const bool tall = page_ == Page::Online || page_ == Page::Rule || page_ == Page::Career;
  for (int i = 0; i < opt_n_; ++i) {
    const bool sel = i == cursor_;
    opt_y_[i] = y;
    if (sel) look.bar(tall ? 24 : cw / 2 - 170, y - 5, tall ? cw - 54 : 334, tall ? 30 : 17);
    if (tall) {
      text_at(40, y, 1, opts[size_t(i)].title, sel ? white : grey);
      text_at(40, y + 12, 1, opts[size_t(i)].detail, sel ? Rgb{255, 214, 200} : grey);
    } else {
      centered(y, 1, opts[size_t(i)].title, sel ? white : grey);
    }
    y += tall ? 36 : 20;
  }
  centered(ch - 20, 1, hint, grey);
}

}  // namespace apo
