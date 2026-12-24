// Desktop app: launcher, then the game. Usage:
//   apartment_punch_out [optional path to your ROM]
//
// Latency design: game logic runs at the NES rate (60.0988 Hz) on its own
// clock. Input is read immediately before each game frame, run-ahead hides
// the game's own frame of delay, and each frame is shown on the very next
// display refresh (120 Hz and higher displays show it sooner). Audio follows
// the game and never holds it back.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <cmath>
#include <vector>

#include "app/career.h"
#include "app/icon_data.h"
#include "app/launcher.h"
#include "app/scene3d.h"
#include "app/settings.h"
#include "app/turns.h"
#include "app/video.h"
#include "core/nes.h"

using namespace apo;

namespace {

uint8_t read_keyboard() {
  const bool* k = SDL_GetKeyboardState(nullptr);
  uint8_t b = 0;
  if (k[SDL_SCANCODE_X] || k[SDL_SCANCODE_L]) b |= kA;  // right punch
  if (k[SDL_SCANCODE_Z] || k[SDL_SCANCODE_K]) b |= kB;  // left punch
  if (k[SDL_SCANCODE_RSHIFT] || k[SDL_SCANCODE_BACKSPACE]) b |= kSelect;
  if (k[SDL_SCANCODE_RETURN]) b |= kStart;
  if (k[SDL_SCANCODE_UP] || k[SDL_SCANCODE_W]) b |= kUp;
  if (k[SDL_SCANCODE_DOWN] || k[SDL_SCANCODE_S]) b |= kDown;
  if (k[SDL_SCANCODE_LEFT] || k[SDL_SCANCODE_A]) b |= kLeft;
  if (k[SDL_SCANCODE_RIGHT] || k[SDL_SCANCODE_D]) b |= kRight;
  return b;
}

uint8_t read_gamepad(SDL_Gamepad* pad, bool punch_xa) {
  if (!pad) return 0;
  uint8_t b = 0;
  auto btn = [&](SDL_GamepadButton x) { return SDL_GetGamepadButton(pad, x); };
  // NES B is the left punch, NES A the right punch.
  if (punch_xa && !two_button_pad(pad)) {
    // X (left face button) = left punch, A (bottom) = right punch.
    if (btn(SDL_GAMEPAD_BUTTON_WEST)) b |= kB;
    if (btn(SDL_GAMEPAD_BUTTON_SOUTH)) b |= kA;
  } else {
    if (btn(SDL_GAMEPAD_BUTTON_EAST) || btn(SDL_GAMEPAD_BUTTON_NORTH)) b |= kA;
    if (btn(SDL_GAMEPAD_BUTTON_SOUTH) || btn(SDL_GAMEPAD_BUTTON_WEST)) b |= kB;
  }
  if (btn(SDL_GAMEPAD_BUTTON_BACK)) b |= kSelect;
  if (btn(SDL_GAMEPAD_BUTTON_START)) b |= kStart;
  int16_t ax = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
  int16_t ay = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
  if (btn(SDL_GAMEPAD_BUTTON_DPAD_UP) || ay < -16000) b |= kUp;
  if (btn(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ay > 16000) b |= kDown;
  if (btn(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || ax < -16000) b |= kLeft;
  if (btn(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || ax > 16000) b |= kRight;
  return b;
}

// Plain dark bezel drawn around the picture when the border option is on.
void draw_border(SDL_Renderer* ren, const SDL_FRect& game, int w, int h) {
  for (int y = 0; y < h; y += 2) {
    float t = float(y) / float(h);
    Uint8 c = Uint8(28 + 18 * (1.0f - std::abs(t - 0.4f)));
    SDL_SetRenderDrawColor(ren, c, c, Uint8(c + 6), 255);
    SDL_FRect r{0, float(y), float(w), 2};
    SDL_RenderFillRect(ren, &r);
  }
  // Recessed frame: a few rings, darkest next to the picture.
  for (int i = 12; i >= 1; --i) {
    Uint8 c = Uint8(4 + i * 2);
    SDL_SetRenderDrawColor(ren, c, c, c, 255);
    SDL_FRect r{game.x - i, game.y - i, game.w + 2 * i, game.h + 2 * i};
    SDL_RenderFillRect(ren, &r);
  }
}

// Player 1's labels are red and player 2's green, bottom right. Notices
// (player -1) are blue, on the left just above them, clear of the score.
void draw_label(SDL_Renderer* ren, const std::string& text, int player, int ww, int wh) {
  const float k = std::max(1.0f, std::floor(float(wh) / 240.0f));
  const float w = 8 * float(text.size()) + 12, h = 16;
  SDL_SetRenderScale(ren, k, k);
  const SDL_FRect box = player < 0 ? SDL_FRect{6, float(wh) / k - 2 * h - 10, w, h}
                                   : SDL_FRect{float(ww) / k - w - 6, float(wh) / k - h - 6, w, h};
  if (player < 0) SDL_SetRenderDrawColor(ren, 36, 44, 110, 255);
  else if (player == 0) SDL_SetRenderDrawColor(ren, 176, 36, 28, 255);
  else SDL_SetRenderDrawColor(ren, 0, 110, 70, 255);
  SDL_RenderFillRect(ren, &box);
  SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
  SDL_RenderRect(ren, &box);
  SDL_RenderDebugText(ren, box.x + 6, box.y + 4, text.c_str());
  SDL_SetRenderScale(ren, 1, 1);
}

class Game {
 public:
  Game(SDL_Window* win, SDL_Renderer* ren, Settings& s, OnlineSession& online, CareerSave& career)
      : win_(win), ren_(ren), s_(s), online_(online), career_(career) {}
  ~Game() { stop(); }

  bool start(const Controls& controls, std::string& err) {
    controls_ = controls;
    label_moment_ = -1;
    pad_missing_ = false;
    if (!nes_.load(s_.rom_for(s_.game), err)) return false;
    // Use the recompiled code when its module is beside the program. Without
    // one the interpreter runs the game, with the same result.
    const char* base = SDL_GetBasePath();
    std::string module_err;
    nes_.use_native(std::string(base ? base : "") + native_module_name(nes_.cart().version), module_err);
    nes_.set_sample_rate(kRate);
    const bool joined = online_.active() && !online_.hosting();
    const bool two = online_.active() || s_.players != PlayerMode::Single;
    turns_.start(s_.players);
    const bool resume = controls.resume && !joined;
    if (resume && !career_.resume(nes_, turns_, two, err)) return false;
    if (online_.active() && !online_.attach(nes_, turns_, err, resume)) return false;
    // Online, the host's computer keeps the career.
    if (!joined) career_.begin(nes_.cart().version, two, resume, turns_);
    SDL_AudioSpec spec{SDL_AUDIO_F32, 1, kRate};
    audio_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    audio_started_ = false;
    smoothed_queue_ = target_bytes();
    SDL_SetRenderVSync(ren_, s_.vsync ? 1 : SDL_RENDERER_VSYNC_DISABLED);
    next_ = SDL_GetPerformanceCounter();
    SDL_SetWindowTitle(win_, title().c_str());
    return true;
  }
  std::string title() const {
    return std::string("Apartment Punch-Out - ") + version_name(nes_.cart().version) +
           (nes_.native() ? " (native code)" : " (interpreter)");
  }

  // F5 / F8: save state files, mainly so testers can send an exact moment.
  std::string states_dir() const {
    char* base = SDL_GetPrefPath("ApartmentPunchOut", "ApartmentPunchOut");
    std::string dir = std::string(base ? base : "") + "states";
    SDL_free(base);
    SDL_CreateDirectory(dir.c_str());
    return dir;
  }
  void save_state() {
    SDL_Time now = 0;
    SDL_GetCurrentTime(&now);
    SDL_DateTime dt{};
    SDL_TimeToDateTime(now, &dt, true);
    char name[96];
    std::snprintf(name, sizeof name, "/state-%04d%02d%02d-%02d%02d%02d.apostate", dt.year, dt.month, dt.day,
                  dt.hour, dt.minute, dt.second);
    std::string path = states_dir() + name;
    std::string err;
    if (nes_.save_file(path, err)) {
      last_state_ = path;
      saved_turns_ = turns_;
      flash_title("State saved: " + path);
    } else {
      flash_title("Save failed: " + err);
    }
  }
  void load_state() {
    if (online_.active()) { flash_title("Loading a state is off in online games"); return; }
    if (last_state_.empty()) { flash_title("No state saved yet this session (F5 saves)"); return; }
    std::string err;
    const bool ok = nes_.load_file(last_state_, err);
    if (ok) { turns_ = saved_turns_; career_.jumped(turns_); }
    flash_title(ok ? "State loaded" : "Load failed: " + err);
  }
  void flash_title(const std::string& t) {
    SDL_SetWindowTitle(win_, t.c_str());
    title_reset_ms_ = SDL_GetTicks() + 4000;
  }

  // The 3D view: switched and steered at any time, also while watching.
  bool view3d() const { return s_.view3d; }
  void toggle_3d() {
    s_.view3d = !s_.view3d;
    s_.save();
    if (s_.view3d) scene_.update(nes_.ppu(), s_);
    else upload_flat();
    show_hint(s_.view3d ? "3D VIEW" : "2D VIEW");
  }
  void next_view(int dir) { show_hint(std::string("VIEW: ") + scene_.next_view(dir)); }
  void reset_view() { scene_.reset_view(); show_hint("VIEW RESET"); }
  void orbit(float dx, float dy) { scene_.orbit(dx, dy); }
  void zoom(float f) { scene_.zoom(f); }
  // The camera of whichever controller is pushing its right stick.
  void steer(SDL_Gamepad* const pads[2]) {
    float x = 0, y = 0;
    for (int i = 0; i < 2; ++i) {
      if (!pads[i]) continue;
      auto axis = [&](SDL_GamepadAxis a) {
        const float v = float(SDL_GetGamepadAxis(pads[i], a)) / 32767.0f;
        return std::abs(v) < 0.2f ? 0.0f : v;
      };
      x += axis(SDL_GAMEPAD_AXIS_RIGHTX);
      y += axis(SDL_GAMEPAD_AXIS_RIGHTY);
    }
    scene_.steer(std::clamp(x, -1.0f, 1.0f), std::clamp(-y, -1.0f, 1.0f), 0);
  }

  void stop() {
    career_.end();
    scene_.release();
    online_.leave();
    if (audio_) SDL_DestroyAudioStream(audio_);
    audio_ = nullptr;
    if (tex_) SDL_DestroyTexture(tex_);
    tex_ = nullptr;
  }

  // One pass of the main loop. Returns after presenting (vsync on) or after
  // a new game frame was shown (vsync off).
  // pads[0] is the first controller, pads[1] the second; either may be null.
  void update(SDL_Gamepad* const pads[2]) {
    const uint64_t freq = SDL_GetPerformanceFrequency();
    const uint64_t period = uint64_t(double(freq) / 60.0988);
    uint64_t now = SDL_GetPerformanceCounter();

    if (!s_.vsync && now < next_) {
      // Sleep until just before the deadline, then spin for precision.
      double wait = double(next_ - now) / double(freq);
      if (wait > 0.0015) SDL_DelayPrecise(uint64_t((wait - 0.001) * 1e9));
      while (SDL_GetPerformanceCounter() < next_) {}
      now = SDL_GetPerformanceCounter();
    }

    if (title_reset_ms_ && SDL_GetTicks() > title_reset_ms_) {
      title_reset_ms_ = 0;
      SDL_SetWindowTitle(win_, title().c_str());
    }
    online_.update();
    if (now >= next_) {
      next_ += period;
      if (now > next_ + period * 6) next_ = now + period;  // resync after a stall
      SDL_PumpEvents();
      if (online_.active()) run_online(pads);
      else run_one_frame(read_player(pads));
    }
    present();
  }

 private:
  static constexpr int kRate = 48000;
  double target_bytes() const { return kRate / 60.0 * sizeof(float) * 4; }  // ~67 ms

  // Both controllers work in single player. With two players each has their
  // own, and only the one whose turn it is does anything.
  uint8_t read_player(SDL_Gamepad* const pads[2]) {
    pad_missing_ = false;
    if (!turns_.two_players()) return read_all(pads);
    const int p = turns_.player();
    if (controls_.keyboard == p && !controls_.pad[p]) return read_keyboard();
    pad_missing_ = !pads[p];
    return read_gamepad(pads[p], s_.punch_xa);
  }
  uint8_t read_all(SDL_Gamepad* const pads[2]) const {
    return read_keyboard() | read_gamepad(pads[0], s_.punch_xa) | read_gamepad(pads[1], s_.punch_xa);
  }

  // Online, everything plugged in here belongs to the one player here.
  void run_online(SDL_Gamepad* const pads[2]) {
    const uint8_t local = read_all(pads);
    for (int i = 0; i < 3; ++i) {
      uint8_t use = 0;
      if (!online_.begin_frame(local, use)) return;
      run_one_frame(use);
      if (!online_.behind()) return;
    }
  }

  void run_one_frame(uint8_t buttons) {
    nes_.set_buttons(0, buttons);
    nes_.run_frame();
    turns_.update(nes_.ram());
    online_.end_frame();
    career_.frame(nes_, turns_);
    pcm_.clear();
    nes_.take_audio(pcm_);
    // Watching the other player needs no run-ahead: there is no input to hide.
    if (s_.run_ahead > 0 && (!online_.active() || online_.my_turn())) {
      // Run ahead: keep the real state, show what the game will draw
      // run_ahead frames from now with the same input, then rewind.
      nes_.save(snap_);
      for (int i = 0; i < s_.run_ahead; ++i) nes_.run_frame();
      nes_.discard_audio();
      upload_frame();
      nes_.load(snap_);
    } else {
      upload_frame();
    }
    queue_audio();
  }

  void queue_audio() {
    if (!audio_ || pcm_.empty()) return;
    SDL_PutAudioStreamData(audio_, pcm_.data(), int(pcm_.size() * sizeof(float)));
    int queued = SDL_GetAudioStreamQueued(audio_);
    if (!audio_started_ && queued >= target_bytes()) {
      SDL_ResumeAudioStreamDevice(audio_);
      audio_started_ = true;
    }
    if (queued > target_bytes() * 3) {
      SDL_ClearAudioStream(audio_);
      SDL_PutAudioStreamData(audio_, pcm_.data(), int(pcm_.size() * sizeof(float)));
      queued = SDL_GetAudioStreamQueued(audio_);
    }
    smoothed_queue_ += 0.05 * (double(queued) - smoothed_queue_);
    double err = std::clamp((smoothed_queue_ - target_bytes()) / target_bytes(), -1.0, 1.0);
    SDL_SetAudioStreamFrequencyRatio(audio_, float(1.0 + 0.005 * err));
  }

  void show_hint(const std::string& t) {
    hint_ = t;
    hint_until_ = SDL_GetTicks() + 2000;
  }

  void upload_frame() {
    if (s_.view3d) scene_.update(nes_.ppu(), s_);
    else upload_flat();
  }

  void upload_flat() {
    int w, h;
    video_.compose(nes_.ppu(), s_, w, h);
    if (!tex_ || w != tex_w_ || h != tex_h_) {
      if (tex_) SDL_DestroyTexture(tex_);
      tex_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
      SDL_SetTextureScaleMode(tex_, s_.filter == Filter::None ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
      tex_w_ = w;
      tex_h_ = h;
    }
    SDL_UpdateTexture(tex_, nullptr, video_.pixels().data(), w * 4);
  }

  void present() {
    int ww, wh;
    SDL_GetRenderOutputSize(ren_, &ww, &wh);
    SDL_SetRenderLogicalPresentation(ren_, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
    SDL_RenderClear(ren_);
    if (s_.view3d) {
      scene_.draw(ren_, s_, ww, wh);
    } else if (tex_) {
      // Fit the picture, honouring the chosen pixel shape.
      float pic_w = float(VideoComposer::canvas_width(s_)) * VideoComposer::pixel_aspect(s_);
      float pic_h = float(VideoComposer::lines(s_));
      float k = std::min(float(ww) / pic_w, float(wh) / pic_h);
      if (s_.border && !s_.widescreen) k *= 0.92f;
      SDL_FRect dst{(ww - pic_w * k) / 2, (wh - pic_h * k) / 2, pic_w * k, pic_h * k};
      if (s_.border && !s_.widescreen) draw_border(ren_, dst, ww, wh);
      SDL_RenderTexture(ren_, tex_, nullptr, &dst);
    }
    draw_turn_label(ww, wh);
    std::string note = online_.active() ? online_.notice() : "";
    // While we play on, an empty seat is only mentioned between fights.
    if (online_.active() && online_.my_turn() && !online_.partner_here() && !turns_.between_fights()) note.clear();
    if (pad_missing_) note = "PLAYER " + std::to_string(turns_.player() + 1) + ": CONNECT YOUR CONTROLLER";
    if (note.empty() && SDL_GetTicks() < hint_until_) note = hint_;
    if (!note.empty()) draw_label(ren_, note, -1, ww, wh);
    SDL_RenderPresent(ren_);
  }

  // Whose turn it is, for a few seconds when the game starts, when a fight
  // has been won or lost, and when the controls change hands.
  void draw_turn_label(int ww, int wh) {
    if (!turns_.two_players()) return;
    const bool online = online_.active(), me = online && online_.my_turn();
    const int moment = turns_.record() * 4 + turns_.player() * 2 + (me ? 1 : 0);
    if (moment != label_moment_) {
      label_moment_ = moment;
      label_until_ = SDL_GetTicks() + kLabelMs;
    }
    if (SDL_GetTicks() >= label_until_) return;
    const std::string who = me ? "YOU" : "PLAYER " + std::to_string(turns_.player() + 1);
    const std::string text = turns_.just_switched() ? "SWITCHING TO " + who
                             : me ? "YOUR TURN" : online ? "WATCHING " + who : who + "'S TURN";
    draw_label(ren_, text, turns_.player(), ww, wh);
  }

  static constexpr Uint64 kLabelMs = 4000;
  int label_moment_ = -1;
  Uint64 label_until_ = 0;
  bool pad_missing_ = false;  // the player whose turn it is has none

  SDL_Window* win_;
  SDL_Renderer* ren_;
  Settings& s_;
  OnlineSession& online_;
  CareerSave& career_;
  Controls controls_;
  Nes nes_;
  Nes::Snapshot snap_;
  TurnTracker turns_, saved_turns_;
  VideoComposer video_;
  Scene3D scene_;
  std::string hint_;  // what a camera or view button just did
  Uint64 hint_until_ = 0;
  SDL_Texture* tex_ = nullptr;
  int tex_w_ = 0, tex_h_ = 0;
  SDL_AudioStream* audio_ = nullptr;
  bool audio_started_ = false;
  double smoothed_queue_ = 0;
  std::vector<float> pcm_;
  uint64_t next_ = 0;
  std::string last_state_;
  uint64_t title_reset_ms_ = 0;

 public:
  // Loads a state file given on the command line (for testing).
  bool load_state_file(const std::string& path, std::string& err) { return nes_.load_file(path, err); }
};

}  // namespace

int main(int argc, char** argv) {
  Settings settings;
  settings.load();
  if (settings.fast_input) {
    // Read pads directly (HIDAPI / Windows raw input) instead of through
    // slower polling layers, and handle their events on a dedicated thread
    // so a busy frame never delays them.
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
  }
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Apartment Punch-Out", SDL_GetError(), nullptr);
    return 1;
  }

  load_pad_layouts();

  SDL_Window* win = SDL_CreateWindow("Apartment Punch-Out", 1280, 720,
                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  SDL_Renderer* ren = SDL_CreateRenderer(win, nullptr);
  if (SDL_Surface* icon = SDL_CreateSurfaceFrom(kIconSize, kIconSize, SDL_PIXELFORMAT_RGBA32,
                                                const_cast<uint8_t*>(kIconRgba), kIconSize * 4)) {
    SDL_SetWindowIcon(win, icon);
    SDL_DestroySurface(icon);
  }
  if (settings.fullscreen) SDL_SetWindowFullscreen(win, true);

  OnlineSession online;
  char* pref = SDL_GetPrefPath("ApartmentPunchOut", "ApartmentPunchOut");
  CareerSave career(std::filesystem::path(reinterpret_cast<const char8_t*>(pref ? pref : "")) / "careers");
  SDL_free(pref);
  Launcher launcher(win, ren, settings, online, career);
  launcher.scan_for_roms();
  if (argc > 1) launcher.accept_rom(argv[1]);  // dragged onto the program

  // Every controller is kept open so that each can be used in the menus; the
  // game itself reads the two in `pads`.
  std::vector<SDL_Joystick*> devices;
  std::vector<SDL_Gamepad*> all_pads;
  SDL_Gamepad* pads[2] = {};
  Game game(win, ren, settings, online, career);
  bool in_game = false, running = true;

  auto start_game = [&] {
    std::string err;
    // Give each player the controller they picked.
    const Controls& c = launcher.setup().controls();
    if (c.chosen && !online.active()) {
      const auto id = [&](int i) { return pads[i] ? SDL_GetGamepadID(pads[i]) : 0; };
      if ((c.pad[0] && c.pad[0] == id(1)) || (c.pad[1] && c.pad[1] == id(0))) std::swap(pads[0], pads[1]);
      for (int i = 0; i < 2; ++i)
        if (c.pad[i] && c.pad[i] != id(i)) pads[i] = SDL_GetGamepadFromID(c.pad[i]);
    } else if (SDL_Gamepad* p = launcher.last_pad() ? SDL_GetGamepadFromID(launcher.last_pad()) : nullptr) {
      if (p != pads[0] && p != pads[1]) pads[0] = p;
    }
    if (game.start(c, err)) in_game = true;
    else {
      online.leave();
      SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Apartment Punch-Out", err.c_str(), win);
    }
  };

  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) running = false;
      if (e.type == SDL_EVENT_JOYSTICK_ADDED) {
        find_pad_layout(e.jdevice.which);
        // Unknown ones too, so that the launcher can offer to set them up.
        if (SDL_Joystick* j = SDL_OpenJoystick(e.jdevice.which)) devices.push_back(j);
      }
      if (e.type == SDL_EVENT_JOYSTICK_REMOVED) {
        std::erase_if(devices, [&](SDL_Joystick* j) {
          if (SDL_GetJoystickID(j) != e.jdevice.which) return false;
          SDL_CloseJoystick(j);
          return true;
        });
      }
      if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
        // The launcher opens pads too, and SDL can report one twice.
        const bool have = std::any_of(all_pads.begin(), all_pads.end(), [&](SDL_Gamepad* p) {
          return SDL_GetGamepadID(p) == e.gdevice.which;
        });
        // Someone's controller coming back mid-game: when player 1 is on the
        // keyboard it can only be player 2's.
        const Controls& c = launcher.setup().controls();
        const bool second_only = in_game && settings.players != PlayerMode::Single && c.chosen && !c.pad[0];
        SDL_Gamepad*& slot = !pads[0] && !second_only ? pads[0] : pads[1];
        if (SDL_Gamepad* p = have ? nullptr : SDL_OpenGamepad(e.gdevice.which)) {
          all_pads.push_back(p);
          if (!slot) slot = p;
        }
      }
      if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
        std::erase_if(all_pads, [&](SDL_Gamepad* p) {
          if (SDL_GetGamepadID(p) != e.gdevice.which) return false;
          for (SDL_Gamepad*& slot : pads) if (slot == p) slot = nullptr;
          SDL_CloseGamepad(p);
          return true;
        });
      }
      if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F11) {
        settings.fullscreen = !settings.fullscreen;
        SDL_SetWindowFullscreen(win, settings.fullscreen);
        settings.save();
      }
      if (in_game) {
        bool back = (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE) ||
                    (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE);
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F5) game.save_state();
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F8) game.load_state();
        // The 3D view: V or left stick click switches, C or the shoulder
        // buttons pick an angle, the mouse or right stick turns it.
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_V) game.toggle_3d();
        if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK) game.toggle_3d();
        if (game.view3d()) {
          if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_C) game.next_view(1);
          if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            if (e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) game.next_view(1);
            if (e.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) game.next_view(-1);
            if (e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) game.reset_view();
          }
          if (e.type == SDL_EVENT_MOUSE_MOTION && (e.motion.state & SDL_BUTTON_LMASK))
            game.orbit(-e.motion.xrel * 0.005f, e.motion.yrel * 0.005f);
          if (e.type == SDL_EVENT_MOUSE_WHEEL) game.zoom(std::exp(e.wheel.y * 0.1f));
          if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT) game.reset_view();
        }
        if (back) {
          game.stop();
          launcher.refresh();
          in_game = false;
          SDL_SetRenderVSync(ren, 1);
          SDL_SetWindowTitle(win, "Apartment Punch-Out");
        }
      } else {
        Launcher::Result r = launcher.handle(e);
        if (r == Launcher::Result::Quit) running = false;
        if (r == Launcher::Result::Start) {
          start_game();
        }
      }
    }
    if (!running) break;
    if (in_game) {
      game.steer(pads);
      game.update(pads);
    } else {
      SDL_Event none{};
      // Picks up a file chosen in the dialog, and an online game starting.
      if (launcher.handle(none) == Launcher::Result::Start) start_game();
      launcher.draw();
      SDL_Delay(8);
    }
  }

  game.stop();
  for (SDL_Gamepad* p : all_pads) SDL_CloseGamepad(p);
  for (SDL_Joystick* j : devices) SDL_CloseJoystick(j);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
