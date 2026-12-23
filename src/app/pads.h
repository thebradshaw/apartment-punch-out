#pragma once
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app/look.h"

namespace apo {

// SDL only treats a controller as a gamepad when it knows the pad's button
// layout. These fill the gaps for pads it doesn't know.

// Loads the layouts players set up themselves. Call after SDL_Init.
void load_pad_layouts();
// Looks a newly connected device up in the community list.
void find_pad_layout(SDL_JoystickID id);
// Pads with only two face buttons have no X, so they always punch with both.
bool two_button_pad(SDL_Gamepad* pad);

// "Press up, press down...": learns the layout of any controller.
class PadTeach {
 public:
  // With no id, the first controller that is pressed is the one set up.
  void open(SDL_JoystickID id = 0);
  bool is_open() const { return open_; }
  // Handles an event, or just looks at the controller when given an empty one.
  void handle(const SDL_Event& e);
  void draw(Look& look);
  // What to tell the player afterwards; empty when cancelled.
  std::string take_message() { std::string m; m.swap(message_); return m; }

 private:
  void choose(SDL_JoystickID id);
  std::string pressed() const;  // the input held now, in SDL's notation
  void next();
  void finish();
  void close();

  bool open_ = false;
  SDL_Joystick* joy_ = nullptr;
  std::vector<Sint16> rest_;  // where each axis sits untouched
  std::vector<std::string> got_;
  std::string held_;  // must be let go before the next step
  std::string message_;
};

}  // namespace apo
