#include "app/pads.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string_view>

#include "app/pad_db.h"

namespace apo {
namespace {
struct Step { const char* ask; const char* target; };
// The bottom button is the left punch and the right one the right punch.
constexpr Step kSteps[] = {
    {"Up", "dpup"}, {"Down", "dpdown"}, {"Left", "dpleft"}, {"Right", "dpright"},
    {"Left punch (NES B)", "a"}, {"Right punch (NES A)", "b"}, {"Start", "start"}, {"Select", "back"},
};
constexpr size_t kStepCount = sizeof kSteps / sizeof kSteps[0];

std::filesystem::path layouts_path() {
  char* dir = SDL_GetPrefPath("ApartmentPunchOut", "ApartmentPunchOut");
  const std::string p = std::string(dir ? dir : "") + "controllers.txt";
  SDL_free(dir);
  return std::filesystem::path(reinterpret_cast<const char8_t*>(p.c_str()));  // SDL paths are UTF-8
}

std::string guid_of(SDL_JoystickID id) {
  char g[33] = {};
  SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), g, sizeof g);
  return g;
}

std::string name_of(SDL_Joystick* j) {
  const char* n = SDL_GetJoystickName(j);
  return n && *n ? n : "Controller";
}
}  // namespace

void load_pad_layouts() {
  std::ifstream f(layouts_path());
  for (std::string line; std::getline(f, line);)
    if (!line.empty()) SDL_AddGamepadMapping(line.c_str());
}

void find_pad_layout(SDL_JoystickID id) {
  if (SDL_IsGamepad(id) || !SDL_GetJoystickVendorForID(id)) return;
  // A GUID holds bus, name checksum, vendor, product and version in turn.
  const std::string g = guid_of(id);
  const char* best = nullptr;
  int best_score = -1;
  for (const char* line : kPadDb) {
    const std::string_view l(line);
    if (l.size() < 32 || l.substr(8, 16) != std::string_view(g).substr(8, 16)) continue;
    const int score = (l.substr(24, 4) == g.substr(24, 4) ? 2 : 0) + (l.substr(0, 4) == g.substr(0, 4) ? 1 : 0);
    if (score > best_score) { best = line; best_score = score; }
  }
  if (best) SDL_SetGamepadMapping(id, best);
}

bool two_button_pad(SDL_Gamepad* pad) {
  if (!SDL_GamepadHasButton(pad, SDL_GAMEPAD_BUTTON_WEST)) return true;
  // The list gives 8BitDo's PC Engine pad an X button that it doesn't have.
  const char* n = SDL_GetGamepadName(pad);
  return n && SDL_strstr(n, "8BitDo P30");
}

void PadTeach::open(SDL_JoystickID id) {
  close();
  open_ = true;
  if (id) choose(id);
}

void PadTeach::close() {
  if (joy_) SDL_CloseJoystick(joy_);
  joy_ = nullptr;
  got_.clear();
  open_ = false;
}

void PadTeach::choose(SDL_JoystickID id) {
  joy_ = SDL_OpenJoystick(id);
  if (!joy_) return;
  rest_.clear();
  for (int i = 0; i < SDL_GetNumJoystickAxes(joy_); ++i) rest_.push_back(SDL_GetJoystickAxis(joy_, i));
  got_.clear();
  held_ = pressed();
}

std::string PadTeach::pressed() const {
  for (int i = 0; i < SDL_GetNumJoystickButtons(joy_); ++i)
    if (SDL_GetJoystickButton(joy_, i)) return "b" + std::to_string(i);
  for (int i = 0; i < SDL_GetNumJoystickHats(joy_); ++i) {
    const Uint8 h = SDL_GetJoystickHat(joy_, i);
    // Only straight directions, not diagonals.
    if (h == SDL_HAT_UP || h == SDL_HAT_RIGHT || h == SDL_HAT_DOWN || h == SDL_HAT_LEFT)
      return "h" + std::to_string(i) + "." + std::to_string(h);
  }
  for (size_t i = 0; i < rest_.size(); ++i) {
    const int v = SDL_GetJoystickAxis(joy_, int(i));
    if (std::abs(v - rest_[i]) < 18000) continue;
    const std::string a = "a" + std::to_string(i);
    if (std::abs(int(rest_[i])) > 20000) return a;  // a trigger: rests at one end
    return (v < rest_[i] ? "-" : "+") + a;
  }
  return "";
}

void PadTeach::next() {
  if (got_.size() == kStepCount) finish();
}

void PadTeach::handle(const SDL_Event& e) {
  if (!open_) return;
  if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
    if (e.key.scancode == SDL_SCANCODE_ESCAPE) { close(); return; }
    if (joy_ && (e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_SPACE)) {
      got_.push_back("");
      next();
      return;
    }
  }
  if (!joy_) {
    if (e.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN) choose(e.jbutton.which);
    else if (e.type == SDL_EVENT_JOYSTICK_HAT_MOTION && e.jhat.value) choose(e.jhat.which);
    return;
  }
  if (!SDL_JoystickConnected(joy_)) {
    message_ = "The controller was disconnected.";
    close();
    return;
  }
  const std::string now = pressed();
  if (now == held_) return;
  held_ = now;
  // One button can't do two things.
  if (now.empty() || std::find(got_.begin(), got_.end(), now) != got_.end()) return;
  got_.push_back(now);
  next();
}

void PadTeach::finish() {
  const SDL_JoystickID id = SDL_GetJoystickID(joy_);
  const std::string guid = guid_of(id);
  std::string name = name_of(joy_);
  std::replace(name.begin(), name.end(), ',', ' ');
  std::string map = guid + "," + name + ",";
  bool any = false;
  for (size_t i = 0; i < kStepCount; ++i) {
    if (got_[i].empty()) continue;
    map += std::string(kSteps[i].target) + ":" + got_[i] + ",";
    any = true;
  }
  if (!any) { close(); return; }
  if (!SDL_SetGamepadMapping(id, map.c_str())) {
    message_ = std::string("Couldn't set up this controller: ") + SDL_GetError();
    close();
    return;
  }
  // Keep it for next time, replacing an earlier setup of the same model.
  std::vector<std::string> keep;
  {
    std::ifstream f(layouts_path());
    for (std::string line; std::getline(f, line);)
      if (!line.empty() && line.compare(0, 32, guid) != 0) keep.push_back(line);
  }
  std::ofstream f(layouts_path(), std::ios::trunc);
  for (const std::string& line : keep) f << line << "\n";
  f << map << "\n";
  message_ = name + " is ready";
  close();
}

void PadTeach::draw(Look& look) {
  const float cw = look.width(), ch = look.height(), mid = cw / 2;
  look.model(Model::Pad);
  look.centered(mid, 26, "SET UP A CONTROLLER", Look::kGold, look.crisp(2));
  if (!joy_) {
    look.centered(mid, 110, "Press any button on the controller", Look::kWhite, look.crisp(1.5f));
    look.centered(mid, 140, "If nothing happens, your computer isn't passing it on to games.", Look::kSoft);
    look.centered(mid, 152, "Try its other mode, or check that the receiver is plugged in.", Look::kSoft);
    look.centered(mid, ch - 20, "Esc: back", Look::kSoft);
    return;
  }
  look.centered(mid, 54, name_of(joy_), Look::kSoft);
  float y = 78;
  for (size_t i = 0; i < kStepCount; ++i, y += 24) {
    const bool here = i == got_.size(), done = i < got_.size();
    if (here) look.bar(mid - 170, y - 6, 334, 20);
    look.text(mid - 150, y, kSteps[i].ask, here ? Look::kWhite : Look::kSoft);
    const std::string r = here ? "Press it now" : !done ? "" : got_[i].empty() ? "Skipped" : "OK";
    look.text(mid + 150 - float(r.size()) * 8, y, r, here ? Look::kWhite : done && !got_[i].empty() ? Look::kGood : Look::kDim);
  }
  look.centered(mid, ch - 20, "Enter: skip this one   Esc: cancel", Look::kSoft);
}

}  // namespace apo
