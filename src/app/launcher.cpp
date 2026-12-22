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
  kOnePlayer, kTwoHere, kTwoOnline,  // these start playing
  kGame, kRom, kWide, kAspect, kFilter, kBorder, kRunAhead, kVsync, kFullscreen,
  kOverscan, kPunch, kFastInput, kPadCheck, kQuit, kCount
};

const char* filter_name(Filter f) {
  switch (f) {
    case Filter::Scanlines: return "Scanlines";
    case Filter::Crt: return "CRT";
    default: return "None";
  }
}

const char* short_name(GameVersion v) {
  switch (v) {
    case GameVersion::PunchOutUSA: return "Punch-Out!! (Mr. Dream)";
    case GameVersion::GoldEdition: return "Punch-Out!! Gold Edition";
    default: return "Mike Tyson's Punch-Out!!";
  }
}

GameVersion next_version(GameVersion v, int dir) {
  static const GameVersion order[] = {GameVersion::MikeTysonRev1, GameVersion::PunchOutUSA, GameVersion::GoldEdition};
  int i = 0;
  for (int k = 0; k < 3; ++k) if (order[k] == v) i = k;
  return order[(i + dir + 3) % 3];
}

std::string file_name(const std::string& p) {
  if (p.empty()) return "(none - press Enter to choose)";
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
    case kWide: s_.widescreen = !s_.widescreen; break;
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
  } else if (item == kTwoHere) {
    setup_.open_local();
  } else if (item == kTwoOnline) {
    setup_.open_online();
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
      case SDL_GAMEPAD_BUTTON_EAST: if (setup_.is_open()) key = 5; break;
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
    case 0: cursor_ = (cursor_ + kCount - 1) % kCount; break;
    case 1: cursor_ = (cursor_ + 1) % kCount; break;
    case 2: change(cursor_, -1); break;
    case 3: change(cursor_, 1); break;
    case 4:
      if (cursor_ <= kTwoOnline && s_.rom_for(s_.game).empty()) {
        status_ = "Choose a ROM for this game first.";
        cursor_ = kRom;
      } else if (cursor_ == kOnePlayer) {
        s_.players = PlayerMode::Single;
        s_.save();
        return Result::Start;
      } else if (cursor_ == kQuit) {
        return Result::Quit;
      } else {
        activate(cursor_);
      }
      break;
    case 5: return Result::Quit;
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

int Launcher::item_at(float wx, float wy) {
  int ww, wh, ow, oh;
  SDL_GetWindowSize(win_, &ww, &wh);
  SDL_GetRenderOutputSize(ren_, &ow, &oh);
  float x = wx * float(ow) / float(ww) / menu_scale_;
  float y = wy * float(oh) / float(wh) / menu_scale_;
  if (setup_.is_open()) return setup_.point(x, y) ? 0 : -1;
  if (x < item_x0_ || x > item_x1_) return -1;
  for (int i = 0; i < kCount; ++i)
    if (y >= item_y_[i] - 3 && y < item_y_[i] + 11) return i;
  return -1;
}

void Launcher::draw_controller_check() {
  int w, h;
  SDL_GetRenderOutputSize(ren_, &w, &h);
  const float scale = h >= 1000 ? 3.0f : 2.0f;
  const float cw = w / scale;
  auto text = [&](float x, float y, const std::string& t, Uint8 r, Uint8 g, Uint8 b) {
    SDL_SetRenderDrawColor(ren_, r, g, b, 255);
    SDL_RenderDebugText(ren_, x, y, t.c_str());
  };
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
  text((cw - 30 * 8) / 2, h / scale - 20, "Esc / B / Enter: back to menu", 120, 120, 140);
}

void Launcher::draw() {
  int w, h;
  SDL_GetRenderOutputSize(ren_, &w, &h);
  const float scale = h >= 1000 ? 3.0f : 2.0f;
  SDL_SetRenderLogicalPresentation(ren_, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
  SDL_SetRenderScale(ren_, scale, scale);
  SDL_SetRenderDrawColor(ren_, 12, 12, 24, 255);
  SDL_RenderClear(ren_);

  const float cw = w / scale;
  auto text = [&](float x, float y, const std::string& t, Uint8 r, Uint8 g, Uint8 b) {
    SDL_SetRenderDrawColor(ren_, r, g, b, 255);
    SDL_RenderDebugText(ren_, x, y, t.c_str());
  };
  auto centered = [&](float y, const std::string& t, Uint8 r, Uint8 g, Uint8 b) {
    text((cw - float(t.size()) * 8) / 2, y, t, r, g, b);
  };

  if (in_pad_check_) {
    draw_controller_check();
    SDL_SetRenderScale(ren_, 1, 1);
    SDL_RenderPresent(ren_);
    return;
  }

  if (setup_.is_open()) {
    menu_scale_ = scale;
    setup_.draw(scale);
    SDL_SetRenderScale(ren_, 1, 1);
    SDL_RenderPresent(ren_);
    return;
  }

  centered(10, "APARTMENT PUNCH-OUT", 255, 214, 90);
  if (native_checked_ != s_.game) {
    native_checked_ = s_.game;
    const char* base = SDL_GetBasePath();
    std::error_code ec;
    native_found_ = std::filesystem::exists(
        std::filesystem::path(reinterpret_cast<const char8_t*>(
            (std::string(base ? base : "") + native_module_name(s_.game)).c_str())), ec);
  }
  if (native_found_) centered(22, "native code ready for this game", 120, 220, 140);
  else centered(22, "no native code for this game: using the interpreter", 150, 150, 170);

  auto onoff = [](bool v) { return std::string(v ? "On" : "Off"); };
  const std::string labels[kCount] = {
      "One player",
      "Two players, same room    a controller each",
      "Two players, online       start a game, or join with a code",
      "Game        " + std::string(short_name(s_.game)),
      "ROM file    " + file_name(s_.rom_for(s_.game)),
      "Widescreen  " + onoff(s_.widescreen),
      "Pixel shape " + std::string(s_.aspect == PixelAspect::Tv ? "TV (8:7)" : "Square"),
      "Filter      " + std::string(filter_name(s_.filter)),
      "Border      " + onoff(s_.border) + (s_.widescreen ? "  (shown when widescreen is off)" : ""),
      "Run-ahead   " + std::to_string(s_.run_ahead) + (s_.run_ahead == 1 ? " frame" : " frames") +
          "  (removes built-in input delay)",
      "VSync       " + std::string(s_.vsync ? "On" : "Off (lowest lag, may tear)"),
      "Fullscreen  " + onoff(s_.fullscreen),
      "Overscan    " + std::string(s_.crop_overscan ? "Hidden, like a TV" : "Shown (all 240 lines)"),
      "Punch keys  " + std::string(s_.punch_xa ? "X = left, A = right (Xbox)" : "A = left, B = right (NES layout)"),
      "Fast input  " + std::string(s_.fast_input ? "On" : "Off") + "  (direct controller reads)",
      "Controller check...",
      "Quit",
  };
  menu_scale_ = scale;
  item_x0_ = 24;
  item_x1_ = cw - 24;
  float y = 38;
  for (int i = 0; i < kCount; ++i) {
    bool sel = i == cursor_;
    if (i == kOnePlayer || i == kGame) {
      if (i == kGame) y += 5;
      text(32, y, i == kGame ? "SETTINGS" : "PLAY", 255, 214, 90);
      y += 13;
    }
    if (i == kQuit) y += 3;
    item_y_[i] = y;
    if (sel) {
      SDL_SetRenderDrawColor(ren_, 50, 50, 90, 255);
      SDL_FRect r{24, y - 3, cw - 48, 14};
      SDL_RenderFillRect(ren_, &r);
    }
    text(32, y, (sel ? "> " : "  ") + labels[i], sel ? 255 : 200, sel ? 255 : 200, sel ? 255 : 210);
    y += 14;
  }
  {
    std::string pad_line = "No controller input yet - press a button or move a stick";
    if (SDL_Gamepad* p = last_pad_ ? SDL_GetGamepadFromID(last_pad_) : nullptr) {
      std::string rate = pad_rate_text(last_pad_);
      pad_line = std::string(SDL_GetGamepadName(p) ? SDL_GetGamepadName(p) : "Controller") + ": " +
                 (rate.empty() ? "move the left stick to measure its report rate" : rate);
    }
    centered(h / scale - 48, pad_line, 150, 190, 230);
  }
  centered(h / scale - 20, "Up/Down: move   Left/Right: change   A/Enter/click: select   Esc: quit",
           120, 120, 140);
  if (!status_.empty()) centered(h / scale - 34, status_, 120, 220, 140);
  else centered(h / scale - 34, "Drag a ROM onto this window to add it", 120, 120, 140);
  SDL_SetRenderScale(ren_, 1, 1);
  SDL_RenderPresent(ren_);
}

}  // namespace apo
