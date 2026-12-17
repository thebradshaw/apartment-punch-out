// Desktop app: SDL3 window, keyboard and gamepad input, nearest-neighbour
// scaling. Usage: apartment_punch_out <path-to-your-rom.nes>
//
// Latency notes: input is read immediately before each emulated frame, the
// frame is presented as soon as it is finished, and the swap interval is set
// to adaptive vsync where available.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <string>
#include <vector>

#include "core/nes.h"
#include "core/palette.h"

using namespace apo;

namespace {

uint8_t read_keyboard() {
  const bool* k = SDL_GetKeyboardState(nullptr);
  uint8_t b = 0;
  if (k[SDL_SCANCODE_X] || k[SDL_SCANCODE_L]) b |= kA;           // right punch
  if (k[SDL_SCANCODE_Z] || k[SDL_SCANCODE_K]) b |= kB;           // left punch
  if (k[SDL_SCANCODE_RSHIFT] || k[SDL_SCANCODE_BACKSPACE]) b |= kSelect;
  if (k[SDL_SCANCODE_RETURN]) b |= kStart;
  if (k[SDL_SCANCODE_UP] || k[SDL_SCANCODE_W]) b |= kUp;
  if (k[SDL_SCANCODE_DOWN] || k[SDL_SCANCODE_S]) b |= kDown;
  if (k[SDL_SCANCODE_LEFT] || k[SDL_SCANCODE_A]) b |= kLeft;
  if (k[SDL_SCANCODE_RIGHT] || k[SDL_SCANCODE_D]) b |= kRight;
  return b;
}

uint8_t read_gamepad(SDL_Gamepad* pad) {
  if (!pad) return 0;
  uint8_t b = 0;
  auto btn = [&](SDL_GamepadButton x) { return SDL_GetGamepadButton(pad, x); };
  if (btn(SDL_GAMEPAD_BUTTON_EAST) || btn(SDL_GAMEPAD_BUTTON_NORTH)) b |= kA;
  if (btn(SDL_GAMEPAD_BUTTON_SOUTH) || btn(SDL_GAMEPAD_BUTTON_WEST)) b |= kB;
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

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Apartment Punch-Out",
                             "Drag your own Punch-Out!! ROM onto the program, or run:\n"
                             "apartment_punch_out <rom.nes>",
                             nullptr);
    return 1;
  }

  Nes nes;
  std::string err;
  if (!nes.load(argv[1], err)) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Apartment Punch-Out", err.c_str(), nullptr);
    return 1;
  }

  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
    std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }
  std::string title = std::string("Apartment Punch-Out - ") + version_name(nes.cart().version);
  SDL_Window* win = SDL_CreateWindow(title.c_str(), 256 * 4, 240 * 4, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  SDL_Renderer* ren = SDL_CreateRenderer(win, nullptr);
  if (!SDL_SetRenderVSync(ren, SDL_RENDERER_VSYNC_ADAPTIVE)) SDL_SetRenderVSync(ren, 1);
  SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, 256, 240);
  SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
  SDL_SetRenderLogicalPresentation(ren, 256, 240, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);

  // Audio never paces the game. Frames run on the CPU clock for the lowest
  // input lag, and the audio stream's playback speed is nudged by up to 0.5%
  // to keep its queue near a target. If the queue still runs far ahead, it is
  // trimmed; if it runs dry, the game carries on and audio catches up.
  constexpr int kRate = 48000;
  nes.set_sample_rate(kRate);
  SDL_AudioSpec spec{SDL_AUDIO_F32, 1, kRate};
  SDL_AudioStream* audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
  std::vector<float> pcm;
  const int bytes_per_frame = int(kRate / 60.0 * sizeof(float));
  const int target_bytes = bytes_per_frame * 4;   // about 67 ms
  const int max_bytes = bytes_per_frame * 12;     // trim beyond about 200 ms
  bool audio_started = false;
  double smoothed_queue = double(target_bytes);

  SDL_Gamepad* pad = nullptr;
  const uint64_t freq = SDL_GetPerformanceFrequency();
  const double frame_period = 1.0 / 60.0988;  // NTSC NES frame rate
  uint64_t next = SDL_GetPerformanceCounter();
  bool running = true;

  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) running = false;
      if (e.type == SDL_EVENT_GAMEPAD_ADDED && !pad) pad = SDL_OpenGamepad(e.gdevice.which);
      if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad && SDL_GetGamepadID(pad) == e.gdevice.which) {
        SDL_CloseGamepad(pad);
        pad = nullptr;
      }
      if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F11)
        SDL_SetWindowFullscreen(win, !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
      if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE) running = false;
    }

    // Wait until it is time for the next game frame, then read input as late as possible.
    uint64_t now = SDL_GetPerformanceCounter();
    if (now < next) {
      double wait = double(next - now) / double(freq);
      if (wait > 0.002) SDL_DelayPrecise(uint64_t((wait - 0.001) * 1e9));
      while (SDL_GetPerformanceCounter() < next) {}
    }
    next += uint64_t(frame_period * double(freq));
    if (SDL_GetPerformanceCounter() > next + freq / 10) next = SDL_GetPerformanceCounter();

    SDL_PumpEvents();
    nes.set_buttons(0, read_keyboard() | read_gamepad(pad));
    nes.run_frame();

    pcm.clear();
    nes.take_audio(pcm);
    if (audio && !pcm.empty()) {
      SDL_PutAudioStreamData(audio, pcm.data(), int(pcm.size() * sizeof(float)));
      int queued = SDL_GetAudioStreamQueued(audio);
      if (!audio_started && queued >= target_bytes) {
        SDL_ResumeAudioStreamDevice(audio);  // start only once a cushion exists
        audio_started = true;
      }
      if (queued > max_bytes) {
        SDL_ClearAudioStream(audio);
        SDL_PutAudioStreamData(audio, pcm.data(), int(pcm.size() * sizeof(float)));
        queued = SDL_GetAudioStreamQueued(audio);
      }
      smoothed_queue += 0.05 * (double(queued) - smoothed_queue);
      double err = (smoothed_queue - target_bytes) / double(target_bytes);
      if (err > 1.0) err = 1.0;
      if (err < -1.0) err = -1.0;
      SDL_SetAudioStreamFrequencyRatio(audio, float(1.0 + 0.005 * err));
    }

    void* pixels;
    int pitch;
    if (SDL_LockTexture(tex, nullptr, &pixels, &pitch)) {
      const uint8_t* idx = nes.ppu().frame();
      for (int y = 0; y < 240; ++y) {
        uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(pixels) + y * pitch);
        for (int x = 0; x < 256; ++x) row[x] = kNesPalette[idx[y * 256 + x] & 63];
      }
      SDL_UnlockTexture(tex);
    }
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    SDL_RenderTexture(ren, tex, nullptr, nullptr);
    SDL_RenderPresent(ren);
  }

  if (audio) SDL_DestroyAudioStream(audio);
  if (pad) SDL_CloseGamepad(pad);
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
