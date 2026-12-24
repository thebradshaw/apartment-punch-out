// Two copies of the game play one career together through a relay, with
// dropped connections, a late joiner and forced differences on the way.
// Usage: apo_online_test <rom> [relay url]   (no url: a relay of its own)
//        apo_online_test --link <rom> <relay url>
// --link only checks the connection: join, share the game, stream 10 seconds
// in real time. It works with any ROM, also the home-made test cartridge.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <thread>

#include "app/career.h"
#include "app/online.h"
#include "netplay/relay_server.h"
#include "script.h"

using namespace apo;

namespace {
double g_clock = 0;
double game_clock() { return g_clock; }
int g_failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("  FAIL line %d: %s\n", __LINE__, #c); g_failures++; } } while (0)

// One player's computer.
struct Side {
  Nes nes;
  TurnTracker turns;
  OnlineSession net;
  Script script;
  std::string name;
  std::map<uint32_t, uint32_t> history;  // frame -> checksum after it
  int swaps = 0, waits = 0;
  bool running = false;
  uint8_t press = 0;  // extra buttons this tick

  explicit Side(const char* n, const std::string& rom) : name(n) {
    std::string err;
    if (!nes.load(rom, err)) { std::printf("%s\n", err.c_str()); std::exit(1); }
    net.set_clock(game_clock);
  }
  void begin(bool resumed = false) {
    std::string err;
    CHECK(net.attach(nes, turns, err, resumed));
    running = true;
  }
  void tick() {
    net.update();
    if (!running) { if (net.should_start()) begin(); else return; }
    int ran = 0;
    do {
      // The script also changes memory; both copies make the same changes
      // at the same frame, so this stays one shared game.
      uint8_t use = 0;
      Script s = script;
      if (!net.begin_frame(press | (net.my_turn() ? moves : 0), use)) { waits++; return; }
      s.step(nes, int(net.frame()));
      script = s;
      nes.set_buttons(0, use);
      nes.run_frame();
      nes.discard_audio();
      if (turns.update(nes.ram())) swaps++;
      net.end_frame();
      uint32_t h = 0;
      for (int i = 0; i < 0x800; ++i) h = h * 31 + nes.ram()[i];
      history[net.frame()] = h;
      if (net.my_turn()) { Script t = script; Nes& n = nes; moves = buttons(t, n); }
    } while (net.behind() && ++ran < 2);
  }
  uint8_t moves = 0;
  // Buttons only: the script's memory changes are undone.
  uint8_t buttons(Script s, Nes& n) {
    uint8_t keep[0x800];
    std::memcpy(keep, n.ram(), sizeof keep);
    const uint8_t b = s.step(n, int(net.frame()) + 1);
    for (int i = 0; i < 0x800; ++i) if (n.ram()[i] != keep[i]) n.poke(uint16_t(i), keep[i]);
    return b;
  }
};

bool run(std::initializer_list<Side*> sides, int ticks, const std::function<bool()>& until = nullptr) {
  for (int i = 0; i < ticks; ++i) {
    g_clock += 1 / 60.0;
    for (Side* s : sides) s->tick();
    if (until && until()) return true;
    std::this_thread::sleep_for(std::chrono::microseconds(300));
  }
  return !until;
}

// Frames both ran must have ended the same, from `from` on.
int differences(const Side& a, const Side& b, uint32_t from, int& compared) {
  int bad = 0;
  compared = 0;
  for (auto& [f, h] : a.history) {
    auto it = b.history.find(f);
    if (f < from || it == b.history.end()) continue;
    compared++;
    if (it->second != h) bad++;
  }
  return bad;
}
}  // namespace

int check_link(const std::string& rom, const std::string& url) {
  auto real = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
  Side a("host", rom), b("friend", rom);
  const double t0 = real();
  auto wait = [&](const std::function<bool()>& until) {
    while (real() - t0 < 40) {
      g_clock = real();
      a.net.update();
      b.net.update();
      if (until()) return true;
      if (a.net.status() == OnlineSession::Status::Failed) { std::printf("host: %s\n", a.net.error().c_str()); return false; }
      if (b.net.status() == OnlineSession::Status::Failed) { std::printf("friend: %s\n", b.net.error().c_str()); return false; }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
  };
  a.net.host(url, a.nes.cart().sha1, PlayerMode::SwapEveryFight);
  if (!wait([&] { return a.net.status() == OnlineSession::Status::Lobby; })) { std::printf("no room\n"); return 1; }
  std::printf("room open after %.0f ms\n", 1000 * (real() - t0));
  b.net.join(url, a.net.code());
  if (!wait([&] { return a.net.partner_here() && !b.net.sha1().empty(); })) { std::printf("could not join\n"); return 1; }
  std::string err;
  if (!a.net.attach(a.nes, a.turns, err)) return 1;
  double next = real(), lag = 0;
  int waits = 0, lags = 0;
  bool joined = false;
  uint32_t done = 0;
  while (done < 600) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    g_clock = real();
    a.net.update();
    b.net.update();
    if (!joined && b.net.should_start()) joined = b.net.attach(b.nes, b.turns, err);
    if (g_clock < next) continue;
    next += 1 / 60.0;
    for (Side* s : {&a, &b}) {
      uint8_t use = 0;
      if (!s->net.begin_frame(uint8_t(done / 5), use)) { waits += s == &b && joined; continue; }
      s->nes.set_buttons(0, use);
      s->nes.run_frame();
      s->nes.discard_audio();
      s->net.end_frame();
    }
    if (joined) { lag += double(a.net.frame()) - double(b.net.frame()); lags++; }
    done++;
  }
  std::printf("watcher ran %u of %u frames, %.0f ms behind on average, waited %d ticks, %d resyncs\n", b.net.frame(),
              a.net.frame(), lags ? lag / lags * 1000 / 60 : -1.0, waits, b.net.resyncs());
  return joined && b.net.frame() > 400 && b.net.resyncs() == 0 ? 0 : 1;
}

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  if (argc > 3 && !std::strcmp(argv[1], "--link")) return check_link(argv[2], argv[3]);
  netplay::RelayServer relay;
  std::string err, url = argc > 2 ? argv[2] : "";
  if (url.empty()) {
    if (!relay.Start(47931, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    url = "ws://127.0.0.1:47931";
  }
  const std::string rom = argv[1];
  auto wall = [&](Side* x, Side* y, const std::function<bool()>& until) {
    for (int i = 0; i < 3000; ++i) {
      x->net.update();
      if (y) y->net.update();
      if (until()) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    return false;
  };
  int n = 0;

  Side a("host", rom), b("friend", rom);
  a.net.host(url, a.nes.cart().sha1, PlayerMode::SwapEveryFight);
  CHECK(wall(&a, nullptr, [&] { return a.net.status() == OnlineSession::Status::Lobby; }));
  if (!a.net.active()) { std::printf("%s\n", a.net.error().c_str()); return 1; }

  std::printf("wrong code is refused\n");
  b.net.join(url, "ZZZZ");
  CHECK(wall(&b, nullptr, [&] { return b.net.status() == OnlineSession::Status::Failed; }));
  std::printf("  \"%s\"\n", b.net.error().c_str());

  std::printf("join and play\n");
  b.net.join(url, " " + a.net.code() + " ");
  CHECK(wall(&a, &b, [&] { return a.net.partner_here() && b.net.partner_here() && !b.net.sha1().empty(); }));
  CHECK(b.net.sha1() == a.nes.cart().sha1);
  a.begin();
  run({&a, &b}, 9000, [&] { return a.swaps >= 2 && b.swaps >= 2; });
  std::printf("  frames %u / %u, swaps %d / %d, watcher waited %d ticks, resyncs %d\n", a.net.frame(), b.net.frame(), a.swaps, b.swaps, b.waits, b.net.resyncs());
  CHECK(a.swaps >= 2 && b.swaps >= 2);
  CHECK(differences(a, b, 0, n) == 0 && n > 1000);
  std::printf("  %d shared frames compared\n", n);
  CHECK(a.net.resyncs() == 0 && b.net.resyncs() == 0);
  CHECK(a.net.my_turn() != b.net.my_turn() || a.turns.player() != b.turns.player());

  std::printf("a third player is turned away\n");
  Side c("third", rom);
  c.net.join(url, a.net.code());
  run({&a, &b, &c}, 900, [&] { return c.net.status() == OnlineSession::Status::Failed; });
  std::printf("  \"%s\"\n", c.net.error().c_str());
  CHECK(c.net.status() == OnlineSession::Status::Failed && a.net.partner_here() && b.net.partner_here());

  auto active = [&]() -> Side& { return a.net.my_turn() ? a : b; };
  auto watcher = [&]() -> Side& { return a.net.my_turn() ? b : a; };

  std::printf("copies that differ are repaired\n");
  watcher().nes.poke(0x391, 7);
  watcher().nes.poke(0x05E0, 0x55);
  watcher().nes.poke(0x0011, 0x55);
  { Side& w = watcher(); run({&a, &b}, 600, [&] { return w.net.resyncs() > 0; }); CHECK(w.net.resyncs() > 0); }
  run({&a, &b}, 120);
  uint32_t from = std::max(a.net.frame(), b.net.frame());
  run({&a, &b}, 300);
  CHECK(differences(a, b, from, n) == 0 && n > 100);

  for (int who = 0; who < 2; ++who) {
    std::printf("%s's connection drops and comes back\n", who ? "the player" : "the watcher");
    (who ? active() : watcher()).net.drop_connection_for_test();
    run({&a, &b}, 1500, [&] { return !a.net.partner_here() || !b.net.partner_here(); });
    run({&a, &b}, 1500, [&] { return a.net.partner_here() && b.net.partner_here(); });
    run({&a, &b}, 200);
    from = std::max(a.net.frame(), b.net.frame()) + 1;
    const uint32_t before = from;
    run({&a, &b}, 400);
    CHECK(differences(a, b, from, n) == 0 && n > 100);
    CHECK(a.net.frame() > before + 200 && b.net.frame() > before + 200);
    std::printf("  %d shared frames compared after it, notice \"%s\"\n", n, a.net.notice().c_str());
  }

  std::printf("both drop at once\n");
  a.net.drop_connection_for_test();
  b.net.drop_connection_for_test();
  run({&a, &b}, 60);
  run({&a, &b}, 2400, [&] { return a.net.partner_here() && b.net.partner_here(); });
  CHECK(a.net.partner_here() && b.net.partner_here());
  run({&a, &b}, 300);
  from = std::max(a.net.frame(), b.net.frame()) + 1;
  run({&a, &b}, 300);
  CHECK(differences(a, b, from, n) == 0 && n > 100);

  std::printf("one leaves, the other plays on, a friend joins late with the code\n");
  Side& stays = watcher();
  Side& goes = active();
  const std::string code = stays.net.code();
  goes.net.leave();
  goes.running = false;
  run({&stays}, 200);
  const uint32_t held = stays.net.frame();
  std::printf("  \"%s\"\n", stays.net.notice().c_str());
  run({&stays}, 60);
  CHECK(stays.net.frame() == held);
  stays.press = kStart;
  run({&stays}, 3);
  stays.press = 0;
  run({&stays}, 200);
  CHECK(stays.net.frame() > held + 150);
  Side d("late", rom);
  d.script = stays.script;
  d.net.join(url, code);
  run({&stays, &d}, 1200, [&] { return d.running && d.net.frame() > held + 400; });
  CHECK(d.running);
  from = std::max(stays.net.frame(), d.net.frame()) + 1;
  // The script keeps its own notes; line them up once.
  d.script = stays.script;
  run({&stays, &d}, 400);
  CHECK(differences(stays, d, from + 60, n) == 0 && n > 100);
  std::printf("  %d shared frames compared\n", n);

  std::printf("a saved career goes on online\n");
  {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "apo_online_test";
    std::filesystem::remove_all(dir);
    CareerSave save(dir);
    Side c("host", rom), d("friend", rom);
    const GameVersion v = c.nes.cart().version;
    c.script.mode = 'l';
    c.turns.start(PlayerMode::SwapOnLoss);
    save.begin(v, true, false, c.turns);
    for (int f = 1; f < 9000 && c.turns.losses() < 1; ++f) {
      c.nes.set_buttons(0, c.script.step(c.nes, f));
      c.nes.run_frame();
      c.nes.discard_audio();
      c.turns.update(c.nes.ram());
      save.frame(c.nes, c.turns);
    }
    for (int f = 0; f < 70; ++f) { c.nes.run_frame(); c.turns.update(c.nes.ram()); save.frame(c.nes, c.turns); }
    save.end();
    Side e("host again", rom);
    CHECK(save.resume(e.nes, e.turns, true, err));
    e.net.host(url, e.nes.cart().sha1, e.turns.mode());
    CHECK(wall(&e, nullptr, [&] { return e.net.status() == OnlineSession::Status::Lobby; }));
    d.net.join(url, e.net.code());
    CHECK(wall(&e, &d, [&] { return e.net.partner_here() && !d.net.sha1().empty(); }));
    e.begin(true);
    run({&e, &d}, 900, [&] { return d.net.frame() > 400; });
    // The host lost the last fight, so the friend is up.
    CHECK(d.running && d.net.my_turn() && !e.net.my_turn());
    CHECK(d.turns.losses() == 1 && d.turns.mode() == PlayerMode::SwapOnLoss);
    CHECK(differences(e, d, 0, n) == 0 && n > 100);
    std::printf("  %d shared frames compared\n", n);
    std::filesystem::remove_all(dir);
  }

  std::printf(g_failures ? "%d FAILURES\n" : "online play OK\n", g_failures);
  return g_failures ? 1 : 0;
}
