#pragma once
#include <SDL3/SDL.h>

#include <memory>
#include <string>
#include <vector>

#include "app/online.h"
#include "app/settings.h"

namespace apo {

// Who holds what. Each player has their own device: a pad (0 = none) or the
// keyboard.
struct Controls {
  SDL_JoystickID pad[2] = {0, 0};
  int keyboard = 0;    // player who has the keyboard
  bool chosen = false; // set in the setup screens
};

// The guided two-player screens, one question at a time: in the same room
// (when to swap, whose controller is whose) or online (start a game or join
// one with a code).
class PlayerSetup {
 public:
  enum class Result { None, Start };
  enum Nav { kNone = -1, kUp, kDown, kLeft, kRight, kOk, kBack };

  PlayerSetup(SDL_Renderer* ren, Settings& s, OnlineSession& online) : ren_(ren), s_(s), online_(online) {}

  void open_local();
  void open_online();
  bool is_open() const { return page_ != Page::Closed; }

  Result handle(const SDL_Event& e, int nav);
  Result tick();
  void draw(float scale);
  // Mouse in menu units; moves the highlight. True if it is on an option.
  bool point(float x, float y);

  const Controls& controls() const { return controls_; }

 private:
  enum class Page { Closed, Online, Rule, Pads, Code, Host, Join, Problem };
  struct Option { std::string title, detail; };

  void go(Page p);
  void back();
  Result choose();
  std::vector<Option> options() const;
  void claim(SDL_JoystickID pad);
  bool rom_for_room();
  void problem(const std::string& why) { why_ = why; go(Page::Problem); }

  SDL_Renderer* ren_;
  Settings& s_;
  OnlineSession& online_;
  Page page_ = Page::Closed;
  bool going_online_ = false;
  int cursor_ = 0;
  float opt_y_[8] = {};
  int opt_n_ = 0;
  Controls controls_;
  int claimed_ = 0;       // players who have picked a controller
  std::string code_ = "    ";
  int code_at_ = 0;
  std::string why_;
  // Tells the player on the online page whether the service can be reached.
  std::unique_ptr<netplay::Connection> probe_;
  enum class Service { Checking, Ready, Unreachable } service_ = Service::Checking;
};

}  // namespace apo
