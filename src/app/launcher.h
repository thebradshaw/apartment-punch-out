#pragma once
#include <SDL3/SDL.h>

#include <map>
#include <string>
#include <vector>

#include "app/look.h"
#include "app/pads.h"
#include "app/player_setup.h"
#include "app/settings.h"

namespace apo {

// Pre-game menu: choose the game version and its ROM, display and latency
// options. The text is SDL's built-in font, so no font files ship.
class Launcher {
 public:
  enum class Result { None, Start, Quit };

  Launcher(SDL_Window* win, SDL_Renderer* ren, Settings& s, OnlineSession& online, const CareerSave& careers)
      : win_(win), ren_(ren), s_(s), careers_(careers), setup_(s, online, careers), look_(ren) {}

  // Handles one event; returns Start or Quit when the menu is done.
  Result handle(const SDL_Event& e);
  void draw();

  // Checks a ROM file, stores it under its detected version, and selects it.
  bool accept_rom(const std::string& path);
  // Looks for ROMs next to the program and in a "roms" folder beside it.
  void scan_for_roms();

  const std::string& status() const { return status_; }
  // Back from the game: look at the saved careers again.
  void refresh() { native_checked_ = GameVersion::Unknown; }
  PlayerSetup& setup() { return setup_; }
  // The controller used last in the menus, 0 if none.
  SDL_JoystickID last_pad() const { return last_pad_; }

 private:
  void change(int item, int dir);
  void draw_controller_check();
  void draw_menu();
  bool in_settings() const;
  void record_pad_event(SDL_JoystickID id, Uint64 timestamp_ns);
  void activate(int item);
  void open_file_dialog();
  static void SDLCALL on_file_chosen(void* user, const char* const* files, int filter);

  SDL_Window* win_;
  SDL_Renderer* ren_;
  Settings& s_;
  const CareerSave& careers_;
  PlayerSetup setup_;
  Look look_;
  int cursor_ = 0;
  bool in_pad_check_ = false;
  PadTeach teach_;
  // Unknown controllers already offered a setup, so cancelling sticks.
  std::vector<SDL_JoystickID> offered_;
  // Menu layout from the last draw, for the mouse (render pixels / scale).
  float menu_scale_ = 2.0f, item_y_[32] = {}, item_h_ = 18, item_x0_ = 0, item_x1_ = 0;
  // Left stick navigation: direction held and when it last repeated.
  int stick_dir_ = -1;
  Uint64 stick_next_ms_ = 0;
  // Most recent controller seen, for the report-rate line on the main menu.
  SDL_JoystickID last_pad_ = 0;
  std::string pad_rate_text(SDL_JoystickID id) const;
  int item_at(float wx, float wy);
  std::vector<SDL_Gamepad*> check_pads_;
  // Recent event times per controller, to estimate how often it reports.
  std::map<SDL_JoystickID, std::vector<Uint64>> pad_times_;
  // Whether the recompiled module for the selected game is installed.
  GameVersion native_checked_ = GameVersion::Unknown;
  bool native_found_ = false;
  CareerSave::Info saved_[2];  // one player, two players
  std::string status_;
  std::string pending_path_;
  SDL_Mutex* pending_lock_ = SDL_CreateMutex();
};

}  // namespace apo
