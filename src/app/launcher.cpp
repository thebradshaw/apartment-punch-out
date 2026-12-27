#include "app/launcher.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <vector>

#include "core/cart.h"
#include "core/native.h"

namespace apo {

namespace {
enum Item {
  kOnePlayer, kTwoHere, kTwoOnline, kGame, kSettings, kQuit,  // main page
  kRom, kWide, kAspect, kFilter, kBorder, kRunAhead, kVsync, kFullscreen,  // settings page
  kOverscan, kPunch, kFastInput, kPadSetup, kPadCheck, kBack, kCount
};
constexpr int kFirstSetting = kRom;

struct Detail { Model model; const char* caption; };

// The model and the explanation shown for each option.
Detail detail_of(int item, const Settings& s) {
  switch (item) {
    case kOnePlayer: return {Model::Glove, "You against everyone"};
    case kTwoHere: return {Model::TwoGloves, "One career, take turns. A controller each"};
    case kTwoOnline: return {Model::Globe, "One career, two homes. Start a game or join with a code"};
    case kGame: return {s.game == GameVersion::GoldEdition ? Model::GoldCartridge : Model::Cartridge, "Left/Right: pick the game"};
    case kSettings: return {Model::Gear, "Picture, controls and speed"};
    case kQuit: return {Model::Door, "Leave the apartment"};
    case kRom: return {Model::Chip, "Your own copy of the game. Or drag it onto this window"};
    case kWide: return {Model::WideTv, "Match your screen. 16:10 is for Steam Deck and many laptops"};
    case kAspect: return {Model::PixelHeart, "TV: as wide as on an old set. Square: exact pixels"};
    case kFilter: return {Model::CrtTv, "The look of an old screen"};
    case kBorder: return {Model::Frame, "A frame around the picture. When widescreen is off"};
    case kRunAhead: return {Model::Stopwatch, "Hides the delay built into the original game"};
    case kVsync: return {Model::TornTv, "Off: lowest lag, but the picture may tear"};
    case kFullscreen: return {Model::BigTv, "F11 also switches"};
    case kOverscan: return {Model::OldTv, "The strips an old TV hid at the top and bottom"};
    case kPunch: return {Model::PunchPad, "Which buttons throw the left and right punch"};
    case kFastInput: return {Model::Bolt, "Reads controllers directly for the shortest delay"};
    case kPadSetup: return {Model::PunchPad, "For a pad that doesn't work, or to change its buttons"};
    case kPadCheck: return {Model::Pad, "Measures how fast your controller reports"};
    default: return {Model::Bell, "Back to the main menu"};
  }
}

const char* wide_name(Wide w) {
  switch (w) {
    case Wide::W16x9: return "16:9";
    case Wide::W16x10: return "16:10";
    default: return "Off";
  }
}

const char* filter_name(Filter f) {
  switch (f) {
    case Filter::Scanlines: return "Scanlines";
    case Filter::Crt: return "CRT";
    default: return "None";
  }
}

const char* short_name(GameVersion v) {
  switch (v) {
    case GameVersion::PunchOutUSA: return "Mr. Dream";
    case GameVersion::GoldEdition: return "Gold Edition";
    default: return "Mike Tyson's";
  }
}

GameVersion next_version(GameVersion v, int dir) {
  static const GameVersion order[] = {GameVersion::MikeTysonRev1, GameVersion::PunchOutUSA, GameVersion::GoldEdition};
  int i = 0;
  for (int k = 0; k < 3; ++k) if (order[k] == v) i = k;
  return order[(i + dir + 3) % 3];
}

std::string file_name(const std::string& p) {
  if (p.empty()) return "None: press Enter";
  return std::filesystem::path(p).filename().string();
}
}  // namespace

bool Launcher::accept_rom(const std::string& path) {
  Cartridge cart;
  std::string err;
  if (!load_cartridge(path, cart, err)) { status_ = err; return false; }
  if (cart.version == GameVersion::Unknown) {
    status_ = "Unrecognised ROM. It must be one of the three supported dumps.";
    return false;
  }
  s_.rom_for(cart.version) = path;
  s_.game = cart.version;
  status_ = std::string("Found ") + version_name(cart.version);
  s_.save();
  return true;
}

void Launcher::scan_for_roms() {
  namespace fs = std::filesystem;
  const char* base = SDL_GetBasePath();
  if (!base) return;
  int found = 0;
  for (fs::path dir : {fs::path(base), fs::path(base) / "roms"}) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) continue;
    for (auto& e : fs::directory_iterator(dir, ec)) {
      if (e.path().extension() != ".nes") continue;
      Cartridge cart;
      std::string err;
      if (load_cartridge(e.path().string(), cart, err) && cart.version != GameVersion::Unknown &&
          s_.rom_for(cart.version).empty()) {
        s_.rom_for(cart.version) = e.path().string();
        found++;
      }
    }
  }
  // Someone with only one of the games can play it straight away.
  if (s_.rom_for(s_.game).empty())
    for (GameVersion v : {GameVersion::MikeTysonRev1, GameVersion::PunchOutUSA, GameVersion::GoldEdition})
      if (!s_.rom_for(v).empty()) { s_.game = v; break; }
  if (found) { status_ = "Found " + std::to_string(found) + " ROM(s) next to the program."; s_.save(); }
}

void SDLCALL Launcher::on_file_chosen(void* user, const char* const* files, int) {
  auto* self = static_cast<Launcher*>(user);
  if (!files || !files[0]) return;
  SDL_LockMutex(self->pending_lock_);
  self->pending_path_ = files[0];
  SDL_UnlockMutex(self->pending_lock_);
}

void Launcher::open_file_dialog() {
  static const SDL_DialogFileFilter filters[] = {{"NES ROM", "nes"}};
  SDL_ShowOpenFileDialog(on_file_chosen, this, win_, filters, 1, nullptr, false);
}

void Launcher::change(int item, int dir) {
  switch (item) {
    case kGame: s_.game = next_version(s_.game, dir); break;
    case kWide:
      s_.widescreen = Wide((int(s_.widescreen) + dir + 3) % 3);
      // An ordinary window takes the new shape too, so no bars appear.
      if (!(SDL_GetWindowFlags(win_) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED))) {
        int w, h;
        SDL_GetWindowSize(win_, &w, &h);
        SDL_SetWindowSize(win_, w, s_.window_height(w));
      }
      break;
    case kAspect: s_.aspect = s_.aspect == PixelAspect::Tv ? PixelAspect::Square : PixelAspect::Tv; break;
    case kFilter: s_.filter = Filter((int(s_.filter) + dir + 3) % 3); break;
    case kBorder: s_.border = !s_.border; break;
    case kRunAhead: s_.run_ahead = (s_.run_ahead + dir + 3) % 3; break;
    case kVsync: s_.vsync = !s_.vsync; break;
    case kFullscreen:
      s_.fullscreen = !s_.fullscreen;
      SDL_SetWindowFullscreen(win_, s_.fullscreen);
      break;
    case kPunch: s_.punch_xa = !s_.punch_xa; break;
    case kOverscan: s_.crop_overscan = !s_.crop_overscan; break;
    case kFastInput:
      s_.fast_input = !s_.fast_input;
      status_ = "Fast input path takes effect next time the program starts.";
      break;
    default: return;
  }
  s_.save();
}

void Launcher::activate(int item) {
  if (item == kRom) {
    open_file_dialog();
  } else if (item == kSettings) {
    cursor_ = kFirstSetting;
  } else if (item == kBack) {
    cursor_ = kSettings;
  } else if (item == kTwoHere) {
    setup_.open_local();
  } else if (item == kTwoOnline) {
    setup_.open_online();
  } else if (item == kPadSetup) {
    teach_.open();
  } else if (item == kPadCheck) {
    in_pad_check_ = true;
    pad_times_.clear();
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    for (int i = 0; i < n; ++i)
      if (SDL_Gamepad* p = SDL_OpenGamepad(ids[i])) check_pads_.push_back(p);
    SDL_free(ids);
  } else {
    change(item, 1);
  }
}

void Launcher::record_pad_event(SDL_JoystickID id, Uint64 t) {
  auto& v = pad_times_[id];
  if (!v.empty() && v.back() == t) return;  // same report, several axes
  v.push_back(t);
  if (v.size() > 240) v.erase(v.begin(), v.begin() + int(v.size() - 240));
}

Launcher::Result Launcher::handle(const SDL_Event& e) {
  // A file picked in the dialog arrives on another thread.
  SDL_LockMutex(pending_lock_);
  std::string picked;
  picked.swap(pending_path_);
  SDL_UnlockMutex(pending_lock_);
  if (!picked.empty()) accept_rom(picked);

  if (teach_.is_open()) {
    teach_.handle(e);
    if (std::string m = teach_.take_message(); !m.empty()) status_ = m;
    return Result::None;
  }
  // A press on a controller with no known layout starts its setup.
  const SDL_JoystickID stranger = e.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN ? e.jbutton.which
                                  : e.type == SDL_EVENT_JOYSTICK_HAT_MOTION && e.jhat.value ? e.jhat.which : 0;
  if (stranger && !SDL_IsGamepad(stranger) &&
      std::find(offered_.begin(), offered_.end(), stranger) == offered_.end()) {
    offered_.push_back(stranger);
    teach_.open(stranger);
    return Result::None;
  }

  if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
    record_pad_event(e.gaxis.which, e.gaxis.timestamp);
    last_pad_ = e.gaxis.which;
  }
  if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) last_pad_ = e.gbutton.which;

  if (in_pad_check_) {
    if (e.type == SDL_EVENT_GAMEPAD_ADDED)
      if (SDL_Gamepad* p = SDL_OpenGamepad(e.gdevice.which)) check_pads_.push_back(p);
    bool back = (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE) ||
                (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST) ||
                (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_RETURN);
    if (back) {
      in_pad_check_ = false;
      for (SDL_Gamepad* p : check_pads_) SDL_CloseGamepad(p);
      check_pads_.clear();
    }
    return Result::None;
  }

  int key = -1;  // 0 up, 1 down, 2 left, 3 right, 4 ok, 5 back
  if (e.type == SDL_EVENT_KEY_DOWN) {
    switch (e.key.scancode) {
      case SDL_SCANCODE_UP: case SDL_SCANCODE_W: key = 0; break;
      case SDL_SCANCODE_DOWN: case SDL_SCANCODE_S: key = 1; break;
      case SDL_SCANCODE_LEFT: case SDL_SCANCODE_A: key = 2; break;
      case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D: key = 3; break;
      case SDL_SCANCODE_RETURN: case SDL_SCANCODE_SPACE: case SDL_SCANCODE_X: key = 4; break;
      case SDL_SCANCODE_ESCAPE: key = 5; break;
      default: break;
    }
  } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
    switch (e.gbutton.button) {
      case SDL_GAMEPAD_BUTTON_DPAD_UP: key = 0; break;
      case SDL_GAMEPAD_BUTTON_DPAD_DOWN: key = 1; break;
      case SDL_GAMEPAD_BUTTON_DPAD_LEFT: key = 2; break;
      case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: key = 3; break;
      case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: key = 4; break;
      case SDL_GAMEPAD_BUTTON_EAST: if (setup_.is_open() || in_settings()) key = 5; break;
      default: break;
    }
  } else if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) {
    accept_rom(e.drop.data);
  } else if (e.type == SDL_EVENT_MOUSE_MOTION) {
    int i = item_at(e.motion.x, e.motion.y);
    if (i >= 0 && !setup_.is_open()) cursor_ = i;
  } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
    int i = item_at(e.button.x, e.button.y);
    if (setup_.is_open()) {
      if (i >= 0 && e.button.button == SDL_BUTTON_LEFT) key = 4;
    } else if (i >= 0) {
      cursor_ = i;
      if (e.button.button == SDL_BUTTON_LEFT) key = 4;
      else if (e.button.button == SDL_BUTTON_RIGHT) key = 2;
    }
  } else if (e.type == SDL_EVENT_MOUSE_WHEEL) {
    key = e.wheel.y > 0 ? 3 : e.wheel.y < 0 ? 2 : -1;
  }

  // Left stick: move once when pushed, then repeat while held.
  {
    SDL_Gamepad* pad = last_pad_ ? SDL_GetGamepadFromID(last_pad_) : nullptr;
    int dir = -1;
    if (pad) {
      int ax = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
      int ay = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
      if (ay < -20000) dir = 0;
      else if (ay > 20000) dir = 1;
      else if (ax < -20000) dir = 2;
      else if (ax > 20000) dir = 3;
    }
    Uint64 now = SDL_GetTicks();
    if (dir != stick_dir_) {
      stick_dir_ = dir;
      if (dir >= 0 && key < 0) { key = dir; stick_next_ms_ = now + 350; }
    } else if (dir >= 0 && now >= stick_next_ms_ && key < 0) {
      key = dir;
      stick_next_ms_ = now + 120;
    }
  }

  if (setup_.is_open()) {
    PlayerSetup::Result r = setup_.handle(e, key);
    if (r == PlayerSetup::Result::None) r = setup_.tick();
    return r == PlayerSetup::Result::Start ? Result::Start : Result::None;
  }

  switch (key) {
    case 0: case 1: {
      // Each page wraps around on its own.
      const int first = in_settings() ? kFirstSetting : 0, n = in_settings() ? kCount - kFirstSetting : kFirstSetting;
      cursor_ = first + (cursor_ - first + (key == 0 ? n - 1 : 1)) % n;
      break;
    }
    case 2: change(cursor_, -1); break;
    case 3: change(cursor_, 1); break;
    case 4:
      if (cursor_ <= kTwoOnline && s_.rom_for(s_.game).empty()) {
        status_ = "Choose a ROM for this game first.";
        cursor_ = kRom;
      } else if (cursor_ == kOnePlayer) {
        s_.players = PlayerMode::Single;
        s_.save();
        if (setup_.open_single() == PlayerSetup::Result::Start) return Result::Start;
      } else if (cursor_ == kQuit) {
        return Result::Quit;
      } else {
        activate(cursor_);
      }
      break;
    case 5:
      if (in_settings()) { cursor_ = kSettings; break; }
      return Result::Quit;
    default: break;
  }
  return Result::None;
}

std::string Launcher::pad_rate_text(SDL_JoystickID id) const {
  auto it = pad_times_.find(id);
  if (it == pad_times_.end() || it->second.size() <= 30) return "";
  std::vector<Uint64> gaps;
  const auto& v = it->second;
  for (size_t i = 1; i < v.size(); ++i)
    if (v[i] > v[i - 1] && v[i] - v[i - 1] < 100000000ull) gaps.push_back(v[i] - v[i - 1]);
  if (gaps.size() <= 20) return "";
  std::sort(gaps.begin(), gaps.end());
  double hz = 1e9 / double(gaps[gaps.size() / 2]);
  char buf[96];
  const char* verdict = hz >= 500 ? "excellent" : hz >= 240 ? "good" : hz >= 120 ? "fair" : "slow";
  std::snprintf(buf, sizeof buf, "about %.0f reports per second (%.1f ms) - %s", hz, 1000.0 / hz, verdict);
  return buf;
}

bool Launcher::in_settings() const { return cursor_ >= kFirstSetting; }

int Launcher::item_at(float wx, float wy) {
  int ww, wh, ow, oh;
  SDL_GetWindowSize(win_, &ww, &wh);
  SDL_GetRenderOutputSize(ren_, &ow, &oh);
  float x = wx * float(ow) / float(ww) / menu_scale_;
  float y = wy * float(oh) / float(wh) / menu_scale_;
  if (setup_.is_open()) return setup_.point(x, y) ? 0 : -1;
  if (x < item_x0_ || x > item_x1_) return -1;
  const int first = in_settings() ? kFirstSetting : 0, last = in_settings() ? kCount : kFirstSetting;
  for (int i = first; i < last; ++i)
    if (y >= item_y_[i] && y < item_y_[i] + item_h_) return i;
  return -1;
}

void Launcher::draw_controller_check() {
  const float cw = look_.width(), ch = look_.height();
  auto text = [&](float x, float y, const std::string& t, Uint8 r, Uint8 g, Uint8 b) { look_.text(x, y, t, {r, g, b}); };
  text(32, 20, "CONTROLLER CHECK", 255, 214, 90);
  text(32, 36, "Move each left stick in fast circles to measure how often it reports.", 170, 170, 190);
  text(32, 48, std::string("Fast input path: ") + (s_.fast_input ? "On (raw input / HIDAPI, own thread)" : "Off"),
       170, 170, 190);

  float y = 72;
  if (check_pads_.empty()) text(32, y, "No controllers found. Plug one in.", 230, 140, 120);
  for (SDL_Gamepad* p : check_pads_) {
    SDL_JoystickID id = SDL_GetGamepadID(p);
    const char* name = SDL_GetGamepadName(p);
    SDL_JoystickConnectionState cs = SDL_GetGamepadConnectionState(p);
    std::string conn = cs == SDL_JOYSTICK_CONNECTION_WIRED ? "wired" : cs == SDL_JOYSTICK_CONNECTION_WIRELESS ? "wireless" : "connection unknown";
    text(32, y, std::string(name ? name : "Controller") + "  (" + conn + ")", 230, 230, 240);

    std::string rate = pad_rate_text(id);
    Uint8 cr = 170, cg = 170, cb = 190;
    if (rate.empty()) rate = "move the stick...";
    else if (rate.find("excellent") != std::string::npos || rate.find("good") != std::string::npos) { cr = 120; cg = 220; cb = 140; }
    else if (rate.find("slow") != std::string::npos) { cr = 230; cg = 140; cb = 120; }
    text(48, y + 12, rate, cr, cg, cb);
    y += 32;
  }

  y += 8;
  text(32, y, "Tips for the lowest input lag:", 255, 214, 90);
  const char* tips[] = {
      "- Use a wired USB connection; Bluetooth adds delay and reports less often.",
      "- Plug straight into the PC rather than a hub.",
      "- Close other controller tools (Steam Input, DS4Windows) unless you need them.",
      "- On Steam Deck, Steam Input handles the controls; this check shows what reaches the game.",
  };
  for (const char* t : tips) { y += 12; text(32, y, t, 170, 170, 190); }
  text((cw - 30 * 8) / 2, ch - 20, "Esc / B / Enter: back to menu", 120, 120, 140);
}

void Launcher::draw() {
  look_.begin();
  menu_scale_ = look_.scale();
  if (teach_.is_open()) teach_.draw(look_);
  else if (in_pad_check_) draw_controller_check();
  else if (setup_.is_open()) setup_.draw(look_);
  else draw_menu();
  SDL_SetRenderScale(ren_, 1, 1);
  SDL_RenderPresent(ren_);
}

void Launcher::draw_menu() {
  const float cw = look_.width(), ch = look_.height();
  const bool settings = in_settings();

  if (native_checked_ != s_.game) {
    native_checked_ = s_.game;
    const char* base = SDL_GetBasePath();
    std::error_code ec;
    native_found_ = std::filesystem::exists(
        std::filesystem::path(reinterpret_cast<const char8_t*>(
            (std::string(base ? base : "") + native_module_name(s_.game)).c_str())), ec);
    for (int i = 0; i < 2; ++i) saved_[i] = careers_.peek(s_.game, i == 1);
  }

  auto onoff = [](bool v) { return std::string(v ? "On" : "Off"); };
  struct Row { std::string name, value; };
  const Row rows[kCount] = {
      {"One player", ""},
      {"Two players, same room", ""},
      {"Two players, online", ""},
      {"Game", short_name(s_.game)},
      {"Settings", ""},
      {"Quit", ""},
      {"ROM file", file_name(s_.rom_for(s_.game))},
      {"Widescreen", wide_name(s_.widescreen)},
      {"Pixel shape", s_.aspect == PixelAspect::Tv ? "TV (8:7)" : "Square"},
      {"Filter", filter_name(s_.filter)},
      {"Border", onoff(s_.border)},
      {"Run-ahead", std::to_string(s_.run_ahead) + (s_.run_ahead == 1 ? " frame" : " frames")},
      {"VSync", onoff(s_.vsync)},
      {"Fullscreen", onoff(s_.fullscreen)},
      {"Overscan", s_.crop_overscan ? "Hidden, like a TV" : "Shown, all 240 lines"},
      {"Punch buttons", s_.punch_xa ? "X left, A right" : "A left, B right"},
      {"Fast input", onoff(s_.fast_input)},
      {"Set up a controller", ""},
      {"Controller check", ""},
      {"Back", ""},
  };

  // Everything is centered, with the option's model large behind it.
  const float mid = cw / 2, left = mid - 184;
  const float lw = std::min(330.0f, (ch - 236) * Look::kLogoShape);
  const Detail d = detail_of(cursor_, s_);
  look_.model(d.model, settings ? 40 : lw / Look::kLogoShape - 6);

  item_x0_ = left;
  item_x1_ = left + 372;
  float y;
  if (!settings) {
    look_.logo(mid, 12, lw);
    y = 12 + lw / Look::kLogoShape + 10;
    item_h_ = 23;
  } else {
    look_.logo(mid - 74, 8, 116);
    look_.text(mid + 4, 24, "SETTINGS", Look::kGold, look_.crisp(2));
    y = 60;
    item_h_ = 16;
  }
  const float k = settings ? 1 : look_.crisp(1.5f);
  for (int i = settings ? kFirstSetting : 0; i < (settings ? int(kCount) : kFirstSetting); ++i) {
    const bool sel = i == cursor_;
    item_y_[i] = y;
    const float ty = y + (item_h_ - 8 * k) / 2;
    if (sel) look_.bar(left, y + 1, 360, item_h_ - 3);
    const float row_w = float(rows[i].name.size() + (rows[i].value.empty() ? 0 : rows[i].value.size() + 2)) * 8 * k;
    const float nx = settings ? left + 14 : mid - row_w / 2;
    look_.text(nx, ty, rows[i].name, sel ? Look::kWhite : Look::kSoft, k);
    if (!rows[i].value.empty()) {
      // Long file names are cut to stay inside the bar.
      const float vx = settings ? left + 136 : nx + float(rows[i].name.size() + 2) * 8 * k;
      std::string v = rows[i].value;
      const size_t room = size_t((left + 356 - vx) / (settings ? 8 : 8 * k));
      if (v.size() > room) v = v.substr(0, room - 2) + "..";
      look_.text(vx, ty, v, sel ? Look::Rgb{255, 226, 120} : Look::kGold, k);
    }
    y += item_h_;
  }

  std::string caption = d.caption;
  if (cursor_ <= kTwoOnline) {
    const CareerSave::Info& i = saved_[cursor_ == kOnePlayer ? 0 : 1];
    if (i.found) caption = "Saved career: " + std::to_string(i.wins) + "-" + std::to_string(i.losses) + ". Continue it or start a new one";
  }
  look_.centered(mid, y + 8, caption, Look::kWhite);

  std::string line;
  Look::Rgb c = Look::kDim;
  if (!status_.empty()) { line = status_; c = Look::kGood; }
  else if (s_.rom_for(s_.game).empty()) { line = "Drag your ROM for this game onto the window"; c = Look::kGold; }
  else if (SDL_Gamepad* p = last_pad_ ? SDL_GetGamepadFromID(last_pad_) : nullptr) {
    const std::string rate = pad_rate_text(last_pad_);
    line = std::string(SDL_GetGamepadName(p) ? SDL_GetGamepadName(p) : "Controller") + ": " +
           (rate.empty() ? "move the left stick to measure it" : rate);
  } else {
    line = native_found_ ? "Native code ready" : "No native code for this game: using the interpreter";
  }
#ifdef APO_VERSION
  const std::string version = "v" APO_VERSION;
  look_.text(cw - 12 - float(version.size()) * 8, 10, version, Look::kDim);
#endif
  look_.centered(mid, ch - 48, line, c);
  look_.centered(mid, ch - 20, settings ? "Up/Down: move   Left/Right: change   B/Esc: back"
                                        : "Up/Down: move   A/Enter/click: choose   Esc: quit", Look::kSoft);
}

}  // namespace apo
