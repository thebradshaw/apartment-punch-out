// Saving and continuing a career, on the real game with a scripted player.
// Usage: apo_career_test <rom>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "app/career.h"
#include "script.h"

using namespace apo;

namespace {
int failures = 0;
void expect(bool ok, const char* what) {
  if (!ok) { std::printf("FAILED: %s\n", what); ++failures; }
}

struct Play {
  Nes nes;
  TurnTracker turns;
  Script script;
  int f = 0;
  void frame(CareerSave& c) {
    nes.set_buttons(0, script.step(nes, ++f));
    nes.run_frame();
    nes.discard_audio();
    turns.update(nes.ram());
    c.frame(nes, turns);
  }
  // Runs until `done`, or gives up after `max` frames.
  template <typename F> bool until(CareerSave& c, F done, int max = 9000) {
    for (int i = 0; i < max; ++i) { frame(c); if (done()) return true; }
    return false;
  }
};

void career(const char* rom, PlayerMode mode, const std::filesystem::path& dir) {
  const bool two = mode != PlayerMode::Single;
  CareerSave save(dir);
  std::string err;
  Play a;
  a.script.mode = 'l';
  if (!a.nes.load(rom, err)) { std::printf("%s\n", err.c_str()); ++failures; return; }
  const GameVersion v = a.nes.cart().version;
  auto info = [&] { return save.peek(v, two); };

  a.turns.start(mode);
  save.begin(v, two, false, a.turns);
  for (int i = 0; i < 400; ++i) a.frame(save);
  save.end();
  expect(!info().found, "the title screen isn't a career");

  save.begin(v, two, false, a.turns);
  expect(a.until(save, [&] { return !a.turns.between_fights(); }), "first bell");
  expect(info().found && info().wins == 0 && info().losses == 0, "saved at the first bell");
  expect(a.until(save, [&] { return a.turns.losses() == 1; }), "first loss");
  for (int i = 0; i < 70; ++i) a.frame(save);
  expect(info().losses == 1 && info().mode == mode && info().player == (two ? 1 : 0), "saved after the loss");

  // Quit in the middle of the next fight, then continue.
  expect(a.until(save, [&] { return !a.turns.between_fights(); }), "second bell");
  for (int i = 0; i < 300; ++i) a.frame(save);
  save.end();
  Play b;
  b.script.mode = 'l';
  b.f = a.f;
  expect(b.nes.load(rom, err) && save.resume(b.nes, b.turns, two, err), "continue");
  expect(b.turns.between_fights() && b.turns.losses() == 1 && b.turns.player() == (two ? 1 : 0), "same record and turn");
  save.begin(v, two, true, b.turns);
  expect(b.until(save, [&] { return !b.turns.between_fights(); }, 700), "the bell comes soon after continuing");
  expect(b.until(save, [&] { return b.turns.losses() == 2; }), "second loss");
  expect(b.turns.player() == 0, "turn after the second loss");

  // Leaving right away keeps the save as it was.
  for (int i = 0; i < 70; ++i) b.frame(save);
  save.end();
  expect(info().losses == 2, "saved after the second loss");

  // The third loss is a game over.
  save.begin(v, two, true, b.turns);
  expect(b.until(save, [&] { return b.turns.losses() == 3; }), "third loss");
  expect(b.until(save, [&] { return b.turns.record() == 0; }), "game over");
  expect(!info().found, "a game over ends the career");
  save.end();
  expect(!info().found, "and it stays gone");

  // A new career after it is kept again; then damage the file.
  save.begin(v, two, false, b.turns);
  expect(b.until(save, [&] { return !b.turns.between_fights(); }), "a new career's bell");
  save.end();
  expect(info().found, "a new career is saved");
  for (const auto& e : std::filesystem::directory_iterator(dir)) {
    std::fstream f(e.path(), std::ios::in | std::ios::out | std::ios::binary);
    f.seekp(2000);
    f.put('x');
    f.put('y');
  }
  expect(!info().found, "a damaged save isn't offered");
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  std::string id;
  for (const char* p = argv[1]; *p; ++p) id += std::isalnum(static_cast<unsigned char>(*p)) ? *p : '_';
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("apo_career_test" + id);
  std::filesystem::remove_all(dir);
  for (PlayerMode m : {PlayerMode::Single, PlayerMode::SwapEveryFight, PlayerMode::SwapOnLoss}) career(argv[1], m, dir);
  std::filesystem::remove_all(dir);
  std::printf(failures ? "careers FAILED\n" : "careers OK\n");
  return failures != 0;
}
