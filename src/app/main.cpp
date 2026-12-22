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
#include <string>
#include <cmath>
#include <vector>

#include "app/icon_data.h"
#include "app/launcher.h"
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
  if (punch_xa) {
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

// Whose turn it is, in the bottom right corner between fights, so nobody
// misses the change.
void draw_turn_label(SDL_Renderer* ren, const TurnTracker& turns, int ww, int wh) {
  const std::string who = "PLAYER " + std::to_string(turns.player() + 1);
  const std::string text = turns.just_switched() ? "SWITCHING TO " + who : who + "'S TURN";
  const float k = std::max(1.0f, std::floor(float(wh) / 240.0f));
  const float w = 8 * float(text.size()) + 12, h = 16;
  SDL_SetRenderScale(ren, k, k);
  const SDL_FRect box{float(ww) / k - w - 6, float(wh) / k - h - 6, w, h};
  if (turns.player() == 0) SDL_SetRenderDrawColor(ren, 176, 36, 28, 255);
  else SDL_SetRenderDrawColor(ren, 0, 110, 70, 255);
  SDL_RenderFillRect(ren, &box);
  SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
  SDL_RenderRect(ren, &box);
  SDL_RenderDebugText(ren, box.x + 6, box.y + 4, text.c_str());
  SDL_SetRenderScale(ren, 1, 1);
}

class Game {
 public:
  Game(SDL_Window* win, SDL_Renderer* ren, Settings& s) : win_(win), ren_(ren), s_(s) {}
  ~Game() { stop(); }

  bool start(std::string& err) {
    if (!nes_.load(s_.rom_for(s_.game), err)) return false;
    // Use the recompiled code when its module is beside the program. Without
    // one the interpreter runs the game, with the same result.
    const char* base = SDL_GetBasePath();
    std::string module_err;
    nes_.use_native(std::string(base ? base : "") + native_module_name(nes_.cart().version), module_err);
    nes_.set_sample_rate(kRate);
    turns_.start(s_.players);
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
    if (last_state_.empty()) { flash_title("No state saved yet this session (F5 saves)"); return; }
    std::string err;
    const bool ok = nes_.load_file(last_state_, err);
    if (ok) turns_ = saved_turns_;
    flash_title(ok ? "State loaded" : "Load failed: " + err);
  }
  void flash_title(const std::string& t) {
    SDL_SetWindowTitle(win_, t.c_str());
    title_reset_ms_ = SDL_GetTicks() + 4000;
  }

  void stop() {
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
    if (now >= next_) {
      next_ += period;
      if (now > next_ + period * 6) next_ = now + period;  // resync after a stall
      SDL_PumpEvents();
      run_one_frame(read_player(pads));
    }
    present();
  }

 private:
  static constexpr int kRate = 48000;
  double target_bytes() const { return kRate / 60.0 * sizeof(float) * 4; }  // ~67 ms

  // Both controllers work in single player. With two players only the one
  // whose turn it is has control: the first pad or the keyboard for player 1,
  // the second pad for player 2. With fewer than two pads they share.
  uint8_t read_player(SDL_Gamepad* const pads[2]) const {
    if (!turns_.two_players() || !pads[1])
      return read_keyboard() | read_gamepad(pads[0], s_.punch_xa) | read_gamepad(pads[1], s_.punch_xa);
    if (turns_.player() == 0) return read_keyboard() | read_gamepad(pads[0], s_.punch_xa);
    return read_gamepad(pads[1], s_.punch_xa);
  }

  void run_one_frame(uint8_t buttons) {
    nes_.set_buttons(0, buttons);
    nes_.run_frame();
    turns_.update(nes_.ram());
    pcm_.clear();
    nes_.take_audio(pcm_);
    if (s_.run_ahead > 0) {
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

  void upload_frame() {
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
    if (tex_) {
      // Fit the picture, honouring the chosen pixel shape.
      float pic_w = float(VideoComposer::canvas_width(s_)) * VideoComposer::pixel_aspect(s_);
      float pic_h = float(VideoComposer::lines(s_));
      float k = std::min(float(ww) / pic_w, float(wh) / pic_h);
      if (s_.border && !s_.widescreen) k *= 0.92f;
      SDL_FRect dst{(ww - pic_w * k) / 2, (wh - pic_h * k) / 2, pic_w * k, pic_h * k};
      if (s_.border && !s_.widescreen) draw_border(ren_, dst, ww, wh);
      SDL_RenderTexture(ren_, tex_, nullptr, &dst);
    }
    if (turns_.two_players() && turns_.between_fights()) draw_turn_label(ren_, turns_, ww, wh);
    SDL_RenderPresent(ren_);
  }

  SDL_Window* win_;
  SDL_Renderer* ren_;
  Settings& s_;
  Nes nes_;
  Nes::Snapshot snap_;
  TurnTracker turns_, saved_turns_;
  VideoComposer video_;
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

  SDL_Window* win = SDL_CreateWindow("Apartment Punch-Out", 1280, 720,
                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  SDL_Renderer* ren = SDL_CreateRenderer(win, nullptr);
  if (SDL_Surface* icon = SDL_CreateSurfaceFrom(kIconSize, kIconSize, SDL_PIXELFORMAT_RGBA32,
                                                const_cast<uint8_t*>(kIconRgba), kIconSize * 4)) {
    SDL_SetWindowIcon(win, icon);
    SDL_DestroySurface(icon);
  }
  if (settings.fullscreen) SDL_SetWindowFullscreen(win, true);

  Launcher launcher(win, ren, settings);
  launcher.scan_for_roms();
  if (argc > 1) launcher.accept_rom(argv[1]);  // dragged onto the program

  SDL_Gamepad* pads[2] = {};
  Game game(win, ren, settings);
  bool in_game = false, running = true;

  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) running = false;
      if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
        // The launcher opens pads too, and SDL can report one twice.
        const bool have = (pads[0] && SDL_GetGamepadID(pads[0]) == e.gdevice.which) ||
                          (pads[1] && SDL_GetGamepadID(pads[1]) == e.gdevice.which);
        SDL_Gamepad*& slot = !pads[0] ? pads[0] : pads[1];
        if (!have && !slot) slot = SDL_OpenGamepad(e.gdevice.which);
      }
      if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
        for (SDL_Gamepad*& p : pads) {
          if (!p || SDL_GetGamepadID(p) != e.gdevice.which) continue;
          SDL_CloseGamepad(p);
          p = nullptr;
        }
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
        if (back) {
          game.stop();
          in_game = false;
          SDL_SetRenderVSync(ren, 1);
          SDL_SetWindowTitle(win, "Apartment Punch-Out");
        }
      } else {
        Launcher::Result r = launcher.handle(e);
        if (r == Launcher::Result::Quit) running = false;
        if (r == Launcher::Result::Start) {
          std::string err;
          if (game.start(err)) in_game = true;
          else SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Apartment Punch-Out", err.c_str(), win);
        }
      }
    }
    if (!running) break;
    if (in_game) {
      game.update(pads);
    } else {
      SDL_Event none{};
      launcher.handle(none);  // pick up a file chosen in the dialog
      launcher.draw();
      SDL_Delay(8);
    }
  }

  game.stop();
  for (SDL_Gamepad* p : pads) if (p) SDL_CloseGamepad(p);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
