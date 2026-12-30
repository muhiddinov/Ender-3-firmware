#include <PrinterHost.h>
#include <unity.h>
#include <algorithm>
#include <vector>

// Follows Marlin 2.1.3 queue.cpp: numbering, checksums, silent drop of repeats.
struct Marlin {
  PrinterHost h;
  std::vector<std::string> ran, file;
  size_t pos = 0;
  long lastN = 0;
  uint32_t now = 0;
  int count = 0, dropOk = 0, corrupt = 0, loseLine = 0;
  bool dead = false, heating = false, slow = false;
  uint32_t dwellEnd = 0;
  std::string buf, out;

  Marlin() {
    h.write = [this](const std::string& s) { for (char c : s) rx(c); };
    h.readLine = [this](std::string& l) { if (pos >= file.size()) return false; l = file[pos++]; return true; };
  }
  void say(const std::string& s) { out += s + "\n"; }
  void ok(bool droppable = true) {
    if (droppable && dropOk && ++count == dropOk) return;
    say("ok");
  }
  void rx(char c) {
    if (dead) return;
    if (c != '\n') { buf += c; return; }
    std::string l; l.swap(buf);
    if (!l.empty()) line(l);
  }
  void line(std::string l) {
    if (l == "M112") { dead = true; say("Error:Printer halted. kill() called!"); return; }
    if (l == "M108") { if (heating) { heating = false; ok(false); } ok(false); return; }
    if (l[0] == 'N') {
      size_t star = l.rfind('*');
      long n = strtol(l.c_str() + 1, nullptr, 10);
      if (loseLine && n == loseLine) { loseLine = 0; return; }
      if (corrupt && n == corrupt) { corrupt = 0; l[star - 1] ^= 1; }
      if (n != lastN + 1) {
        if (n == lastN || n == lastN - 1) return;
        resend(); return;
      }
      uint8_t cs = 0; for (size_t i = 0; i < star; i++) cs ^= (uint8_t)l[i];
      if (atoi(l.c_str() + star + 1) != cs) { resend(); return; }
      lastN = n;
      l = l.substr(l.find(' ') + 1, star - l.find(' ') - 1);
    }
    else if (l.rfind("M110 N", 0) == 0) { lastN = atol(l.c_str() + 6); ok(false); return; }
    ran.push_back(l);
    if (l.rfind("M109", 0) == 0) { heating = true; return; }
    if (slow && l.rfind("G4 S", 0) == 0) { dwellEnd = now + atoi(l.c_str() + 4) * 1000; return; }
    ok();
  }
  void resend() { say("Resend: " + std::to_string(lastN + 1)); ok(false); }
  void run(int steps, uint32_t dt = 5) {
    while (steps--) {
      now += dt; h.poll(now);
      if (slow && now % 2000 < dt && (heating || dwellEnd)) say("echo:busy: processing");
      if (dwellEnd && now >= dwellEnd) { dwellEnd = 0; ok(); }
      std::string o; o.swap(out);
      for (char c : o) h.receive(c, now);
    }
  }
  void connect() { run(10); TEST_ASSERT_TRUE(h.state() == PrinterHost::State::Idle); ran.clear(); }
  void print(int n) {
    for (int i = 0; i < n; i++) file.push_back("G1 X" + std::to_string(i) + " ; c");
    TEST_ASSERT_TRUE(h.startPrint());
  }
  void expectPrinted(int n) {
    std::vector<std::string> x;
    for (auto& r : ran) if (r.rfind("G1 X", 0) == 0) x.push_back(r);
    TEST_ASSERT_EQUAL(n, (int)x.size());
    for (int i = 0; i < n; i++) TEST_ASSERT_EQUAL_STRING(("G1 X" + std::to_string(i)).c_str(), x[i].c_str());
    TEST_ASSERT_TRUE(h.state() == PrinterHost::State::Idle);
  }
  bool did(const char* c) { return std::find(ran.begin(), ran.end(), c) != ran.end(); }
};
using S = PrinterHost::State;

void setUp() {} void tearDown() {}

void test_frame() { TEST_ASSERT_EQUAL_STRING("N3 T0*57\n", PrinterHost::frame(3, "T0").c_str()); }
void test_print() { Marlin m; m.connect(); m.print(200); m.run(1000); m.expectPrinted(200); }
void test_corrupt() { Marlin m; m.connect(); m.corrupt = 50; m.print(100); m.run(1000); m.expectPrinted(100); }
void test_lost_ok() { Marlin m; m.connect(); m.dropOk = 40; m.print(100); m.run(1000, 100); m.expectPrinted(100); }
void test_lost_line() { Marlin m; m.connect(); m.loseLine = 30; m.print(100); m.run(1000, 100); m.expectPrinted(100); }
void test_printer_dies() {
  Marlin m; m.connect(); m.print(1000); m.run(50); m.dead = true; m.run(1000, 100);
  TEST_ASSERT_TRUE(m.h.state() == S::Fault);
}
void test_printer_restarts() {
  Marlin m; m.connect(); m.print(1000); m.run(50); m.lastN = 0; m.say("start"); m.run(5);
  TEST_ASSERT_TRUE(m.h.state() == S::Fault);
  m.h.printerWasReset(); m.run(20);
  TEST_ASSERT_TRUE(m.h.state() == S::Idle);
}
void test_estop() {
  Marlin m; m.connect(); m.print(1000); m.run(50); size_t n = m.ran.size();
  m.h.emergencyStop(); m.run(100);
  TEST_ASSERT_TRUE(m.dead); TEST_ASSERT_TRUE(m.h.state() == S::Fault); TEST_ASSERT_EQUAL(n, m.ran.size());
}
void test_pause_resume() {
  Marlin m; m.connect(); m.file = {"G90", "G1 Z5 F1200"}; m.print(100); m.run(10);
  m.say(" T:200.0 /200.0 B:60.0 /60.0 @:0"); m.run(1);
  TEST_ASSERT_TRUE(m.h.pause()); m.run(20); size_t n = m.ran.size(); m.run(100);
  TEST_ASSERT_EQUAL(n, m.ran.size()); TEST_ASSERT_TRUE(m.did("G1 Z15.000 F600"));
  TEST_ASSERT_TRUE(m.h.resume()); m.run(10); TEST_ASSERT_TRUE(m.did("M109 S200"));
  m.heating = false; m.say("ok"); m.run(1000);
  TEST_ASSERT_TRUE(m.did("G1 Z5.000 F600")); TEST_ASSERT_TRUE(m.did("G1 F1200")); m.expectPrinted(100);
}
void test_cancel_while_heating_then_print() {
  Marlin m; m.connect(); m.file = {"M109 S200", "G1 Y1"}; TEST_ASSERT_TRUE(m.h.startPrint()); m.run(10);
  TEST_ASSERT_TRUE(m.heating); TEST_ASSERT_TRUE(m.h.cancel()); m.run(30);
  TEST_ASSERT_TRUE(m.did("M104 S0")); TEST_ASSERT_TRUE(m.did("M140 S0")); TEST_ASSERT_FALSE(m.did("G1 Y1"));
  m.file.clear(); m.pos = 0; m.ran.clear(); m.corrupt = m.lastN + 20; m.print(100); m.run(1000); m.expectPrinted(100);
}
void test_slow_boot() {
  Marlin m; m.dead = true; m.run(200, 100); TEST_ASSERT_TRUE(m.h.state() == S::Offline);
  m.dead = false; m.run(100, 100); m.ran.clear(); m.corrupt = m.lastN + 10; m.print(50); m.run(500); m.expectPrinted(50);
}
void test_commands() {
  Marlin m; m.connect(); TEST_ASSERT_TRUE(m.h.quiet());
  TEST_ASSERT_FALSE(m.h.command("G1 X1\nM104 S250")); TEST_ASSERT_TRUE(m.h.command("G28")); TEST_ASSERT_FALSE(m.h.quiet()); m.run(5); TEST_ASSERT_TRUE(m.h.quiet());
  TEST_ASSERT_TRUE(m.did("G28")); m.print(50); m.run(5);
  TEST_ASSERT_FALSE(m.h.command("G28")); TEST_ASSERT_TRUE(m.h.command("M106 S99")); m.run(500);
  TEST_ASSERT_TRUE(m.did("M106 S99")); m.expectPrinted(50);
}
void test_jog() {
  Marlin m; m.connect(); std::vector<std::string> said; m.h.log = [&](const std::string& s) { said.push_back(s); };
  TEST_ASSERT_TRUE(m.h.jog("X-10 F3000")); m.run(10);
  TEST_ASSERT_TRUE(m.ran == (std::vector<std::string>{"G91", "G1 X-10 F3000", "G90"}));
  for (int i = 0; i < 10; i++) TEST_ASSERT_TRUE(m.h.jog("X1"));
  TEST_ASSERT_TRUE(m.h.command("M105")); TEST_ASSERT_FALSE(m.h.jog("X1"));    // no room for all three
  m.run(100); TEST_ASSERT_TRUE(m.ran.back() == "M105");
  TEST_ASSERT_TRUE(said.empty()); m.say("echo:hi"); m.say(" T:20.0 /0.0 B:20.0 /0.0"); m.run(2);
  TEST_ASSERT_TRUE(said == (std::vector<std::string>{"echo:hi"}));
  m.print(5); TEST_ASSERT_FALSE(m.h.jog("X1"));
}
void test_fan_and_speed() {
  Marlin m; m.connect(); m.h.command("M106 S128"); m.h.command("M220 S150"); m.run(10);
  TEST_ASSERT_EQUAL(50, m.h.fan); TEST_ASSERT_EQUAL(150, m.h.speed);
  m.print(5); m.run(20); TEST_ASSERT_EQUAL(100, m.h.speed); TEST_ASSERT_TRUE(m.did("M220 S100"));
  m.h.command("M107"); m.run(5); TEST_ASSERT_EQUAL(0, m.h.fan);
}
void test_slicer_time() {
  Marlin m; m.connect(); std::vector<std::string> said; m.h.log = [&](const std::string& s) { said.push_back(s); };
  m.file = {"M73 P0 R20", "G1 X0", "M73 P5 R19", "G1 X1"}; TEST_ASSERT_TRUE(m.h.startPrint()); m.run(20);
  TEST_ASSERT_INT_WITHIN(2, 19 * 60, m.h.secondsLeft()); m.expectPrinted(2);
  for (auto& r : m.ran) TEST_ASSERT_TRUE(r.rfind("M73", 0) != 0);
  m.say("//action:notification Bed Heating..."); m.run(2); TEST_ASSERT_TRUE(said.empty());
  m.file.clear(); m.pos = 0; m.print(1); TEST_ASSERT_EQUAL(-1, m.h.secondsLeft());
}
// A print that really takes 1.5 times the slicer's estimate, after 5 minutes of heating
void test_time_left_learns() {
  Marlin m; m.connect(); std::vector<std::string> f = {"M73 P0 R40", "M109 S200"};
  for (int i = 39; i >= 0; i--) { f.push_back("G4 S90"); f.push_back("M73 P1 R" + std::to_string(i)); }
  m.file = f; m.slow = true; TEST_ASSERT_TRUE(m.h.startPrint());
  m.run(3000, 100); TEST_ASSERT_EQUAL(2400, m.h.secondsLeft());               // still heating: no countdown
  m.heating = false; m.say("ok"); m.run(9000, 100);                           // 15 minutes of printing
  TEST_ASSERT_INT_WITHIN(270, 40 * 90 - 900, m.h.secondsLeft());              // within 10%; the slicer alone is 35% off
  m.run(3000, 100); TEST_ASSERT_INT_WITHIN(60, 40 * 90 - 1200, m.h.secondsLeft());
  TEST_ASSERT_TRUE(m.h.pause()); m.run(1000, 100); const int left = m.h.secondsLeft();
  m.run(6000, 100); TEST_ASSERT_EQUAL(left, m.h.secondsLeft());               // a pause does not count
  m.h.speed = 200; TEST_ASSERT_INT_WITHIN(1, left / 2, m.h.secondsLeft());
}
void test_presents_the_print() {
  using V = std::vector<std::string>;
  auto tail = [](Marlin& m, size_t n) { return V(m.ran.end() - std::min(n, m.ran.size()), m.ran.end()); };
  const V end = {"M104 S0", "M140 S0", "M107", "G90", "G1 Z32.000 F600", "G1 X0.0 Y164.5 F3000", "M84"};
  { Marlin m; m.connect(); m.file = {"G28", "G1 Z12 F600", "G1 X5"}; m.h.startPrint(); m.run(60);       // finished
    TEST_ASSERT_TRUE(tail(m, 7) == end); TEST_ASSERT_TRUE(m.h.quiet()); }
  { Marlin m; m.connect(); m.file = {"G28", "G1 Z12 F600"}; m.file.resize(500, "G1 X5"); m.h.startPrint(); m.run(50);
    TEST_ASSERT_TRUE(m.h.cancel()); m.run(60); TEST_ASSERT_TRUE(tail(m, 7) == end); }                   // cancelled
  { Marlin m; m.connect(); m.file = {"G28", "G1 Z12 F600"}; m.file.resize(500, "G1 X5"); m.h.startPrint(); m.run(50);
    m.h.pause(); m.run(10); TEST_ASSERT_TRUE(m.h.cancel()); m.run(60); TEST_ASSERT_TRUE(tail(m, 7) == end); }
  { Marlin m; m.connect(); m.file = {"G28", "G1 Z240 F600"}; m.h.startPrint(); m.run(60);               // no room above
    TEST_ASSERT_TRUE(m.did("G1 Z245.000 F600")); }
  { Marlin m; m.connect(); m.file = {"G1 Z12", "M109 S200"}; m.h.startPrint(); m.run(20); m.h.cancel(); m.run(60);
    TEST_ASSERT_FALSE(m.did("G1 X0.0 Y164.5 F3000")); TEST_ASSERT_TRUE(m.did("M104 S0")); TEST_ASSERT_TRUE(m.did("M84")); }  // never homed
}
// The end of a real file from Creality Print's Ender-3 profile
void test_limits_the_slicers_lift() {
  Marlin m; m.connect();
  m.file = {"G28", "G1 Z50 F240", "G1 X2 Y10 F3000", "G1 Z0.28 F240", "G1 X2 Y140 E10 F1500", "G1 Z2 F240",
            "G1 Z12 F600", "G1 X50 Y50 E1", "G0 X9 Y9 Z12.4 F9000",
            "G1 Z14 F600", "G1 X5 Y188 F9000", "G1 Z82 F600", "G1 Z150 F600 ; further up", "M84 X Y E"};
  m.h.startPrint(); m.run(100);
  for (const char* c : {"G1 Z50 F240", "G0 X9 Y9 Z12.4 F9000", "G1 Z14 F600", "G1 Z32.000 F600"}) TEST_ASSERT_TRUE(m.did(c));
  TEST_ASSERT_FALSE(m.did("G1 Z82 F600")); TEST_ASSERT_FALSE(m.did("G1 Z150 F600"));
  TEST_ASSERT_TRUE(m.ran[m.ran.size() - 3] == "G1 Z32.000 F600");
}
using V = std::vector<std::string>;
static V since(Marlin& m, size_t n) { return V(m.ran.begin() + n, m.ran.end()); }
void test_pause_keeps_the_extruder_mode() {
  for (const char* mode : {"M83", "M82"}) {
    Marlin m; m.connect(); m.file = {"G28", "G90", mode, "G1 Z5 F600", "G1 X3 Y4 F1200"}; m.file.resize(300, "G1 X5 E1");
    m.h.startPrint(); m.run(30); m.h.pause(); m.run(20); size_t n = m.ran.size(); m.h.resume(); m.run(4);
    V r = since(m, n); r.resize(3); TEST_ASSERT_TRUE(r == (V{"G1 Z5.000 F600", "G1 F1200", mode}));
  }
}
void test_filament_change_in_a_print() {
  Marlin m; m.connect(); m.h.hotendTarget = 210;
  m.file = {"G28", "M83", "G1 Z5 F600", "G1 X30 Y40 E2 F1200", "M600", "G1 X31 E3"}; m.h.startPrint(); m.run(40);
  TEST_ASSERT_TRUE(m.h.state() == S::Paused); TEST_ASSERT_TRUE(m.h.filamentWanted()); TEST_ASSERT_FALSE(m.did("M600"));
  TEST_ASSERT_TRUE(since(m, m.ran.size() - 3) == (V{"G90", "G1 Z25.000 F600", "G1 X0.0 Y164.5 F3000"}));
  size_t n = m.ran.size(); TEST_ASSERT_TRUE(m.h.filament(PrinterHost::Filament::Purge, 0));
  TEST_ASSERT_FALSE(m.h.filament(PrinterHost::Filament::Load, 0));                   // one at a time
  m.run(5); TEST_ASSERT_TRUE(m.heating); m.heating = false; m.say("ok"); m.run(30);
  TEST_ASSERT_TRUE(since(m, n) == (V{"M109 S210", "M83", "G1 E20 F180", "M400", "M83", "G92 E2.00000"}));
  m.h.filament(PrinterHost::Filament::Load, 0); m.run(5); TEST_ASSERT_TRUE(m.heating); n = m.ran.size();
  TEST_ASSERT_TRUE(m.h.filamentStop()); m.run(40);
  TEST_ASSERT_TRUE(since(m, n) == (V{"G90", "G1 Z25.000 F600", "G1 X0.0 Y164.5 F3000", "M83", "G92 E2.00000"}));
  n = m.ran.size(); m.h.resume(); m.run(5); m.heating = false; m.say("ok"); m.run(40);
  V r = since(m, n); r.resize(6);
  TEST_ASSERT_TRUE(r == (V{"M109 S210", "G1 X30.000 Y40.000 F3000", "G1 Z5.000 F600", "G1 F1200", "M83", "G1 X31 E3"}));
}
void test_filament_when_idle() {
  Marlin m; m.connect(); using F = PrinterHost::Filament;
  TEST_ASSERT_FALSE(m.h.filament(F::Load, 0)); TEST_ASSERT_FALSE(m.h.filament(F::Load, 150)); TEST_ASSERT_FALSE(m.h.filament(F::Load, 300));
  for (F f : {F::Unload, F::Load}) {
    m.ran.clear(); TEST_ASSERT_TRUE(m.h.filament(f, 200)); m.run(5); m.heating = false; m.say("ok"); m.run(80);
    int sum = 0; for (auto& c : m.ran) if (c.rfind("G1 E", 0) == 0) { int e = atoi(c.c_str() + 4); TEST_ASSERT_TRUE(abs(e) <= 100); sum += e; }
    TEST_ASSERT_EQUAL(f == F::Load ? 430 : -435, sum); TEST_ASSERT_TRUE(m.ran.back() == "M82"); TEST_ASSERT_FALSE(m.h.working());
  }
  m.print(50); m.run(5); TEST_ASSERT_FALSE(m.h.filament(F::Load, 200));
}
void test_level() {
  Marlin m; m.connect();
  TEST_ASSERT_FALSE(m.h.level(3, 0, false)); TEST_ASSERT_TRUE(m.h.level(0, 0, false)); m.run(30);
  TEST_ASSERT_TRUE(m.ran == (V{"M84 S600", "G28", "G90", "G1 Z5 F600", "G1 X30.0 Y30.0 F6000", "M400"}));
  size_t n = m.ran.size(); m.h.level(2, 1, true); m.run(30);                          // no second homing
  TEST_ASSERT_TRUE(since(m, n) == (V{"G90", "G1 Z5 F600", "G1 X205.0 Y117.5 F6000", "G1 Z0 F300", "M400"}));
  n = m.ran.size(); m.run(6000, 100); m.h.level(1, 1, false); m.run(30); TEST_ASSERT_TRUE(since(m, n)[1] == "G28");  // timed out
  TEST_ASSERT_TRUE(m.h.levelDone()); m.run(30); TEST_ASSERT_TRUE(m.ran.back() == "M84"); TEST_ASSERT_FALSE(m.h.levelReady());
  m.print(50); m.run(3); TEST_ASSERT_FALSE(m.h.level(0, 0, false));
}
int main() {
  UNITY_BEGIN();
  RUN_TEST(test_frame); RUN_TEST(test_print); RUN_TEST(test_corrupt); RUN_TEST(test_lost_ok); RUN_TEST(test_lost_line);
  RUN_TEST(test_printer_dies); RUN_TEST(test_printer_restarts); RUN_TEST(test_estop); RUN_TEST(test_pause_resume);
  RUN_TEST(test_cancel_while_heating_then_print); RUN_TEST(test_slow_boot); RUN_TEST(test_commands);
  RUN_TEST(test_jog); RUN_TEST(test_slicer_time); RUN_TEST(test_time_left_learns); RUN_TEST(test_presents_the_print); RUN_TEST(test_limits_the_slicers_lift);
  RUN_TEST(test_pause_keeps_the_extruder_mode); RUN_TEST(test_filament_change_in_a_print);
  RUN_TEST(test_filament_when_idle); RUN_TEST(test_level); RUN_TEST(test_fan_and_speed);
  return UNITY_END();
}
