#include "PrinterHost.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static bool starts(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
static bool has(const std::string& s, const char* p) { return s.find(p) != std::string::npos; }

static bool param(const std::string& cmd, char k, float& v) {
  size_t sp = cmd.find(' ');
  if (sp == std::string::npos) return false;
  size_t p = cmd.find(k, sp);
  if (p == std::string::npos) return false;
  const char* b = cmd.c_str() + p + 1; char* e;
  float x = strtof(b, &e);
  if (e == b) return false;
  v = x; return true;
}

static std::string word(const std::string& c) { return c.substr(0, c.find(' ')); }

static std::string fmt(const char* f, float v) {
  char b[48]; snprintf(b, sizeof b, f, (double)v); return b;
}

const char* PrinterHost::name(State s) {
  switch (s) {
    case State::Offline:  return "offline";
    case State::Idle:     return "idle";
    case State::Printing: return "printing";
    case State::Paused:   return "paused";
    default:              return "fault";
  }
}

std::string PrinterHost::clean(const std::string& raw) {
  std::string s = raw.substr(0, raw.find(';'));
  size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return "";
  size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

std::string PrinterHost::frame(uint32_t n, const std::string& cmd) {
  std::string s = "N" + std::to_string(n) + " " + cmd;
  uint8_t cs = 0;
  for (char c : s) cs ^= (uint8_t)c;
  return s + "*" + std::to_string(cs) + "\n";
}

void PrinterHost::transmit(const std::string& cmd, uint32_t now) {
  const std::string w = word(cmd);
  float v;
  if (w == "M106") fan = param(cmd, 'S', v) ? (int)(v * 100 / 255 + 0.5f) : 100;
  else if (w == "M107") fan = 0;
  else if (w == "M220" && param(cmd, 'S', v)) speed = (int)v;
  else if ((w == "M84" || w == "M18") && !param(cmd, 'S', v)) levelReady_ = false;   // may be moved by hand
  inFlight_ = cmd; waitingOk_ = true; resend_ = -1; lastRx_ = now;
  write(frame(lineNo_, cmd));
}

void PrinterHost::connected() {
  state_ = State::Idle; error_.clear(); queue_.clear();
  lineNo_ = 0; waitingOk_ = false; waitingUser_ = false; retries_ = 0; resend_ = -1;
  absolute_ = true; zKnown_ = homed_ = false; lifted_ = false; printZ_ = 0;
  eRelative_ = xKnown_ = yKnown_ = parked_ = filamentWanted_ = levelReady_ = false; e_ = 0;
  fan = 0; speed = 100;
  extraOk_ = hellos_ - 1; extraSince_ = now_; hellos_ = 0;
  push("M155 S2");   // temperature report every 2 s
}

void PrinterHost::lost(const std::string& why) {
  const bool wasActive = active();
  queue_.clear(); waitingOk_ = false; helloSent_ = false; waitingUser_ = false;
  hellos_ = extraOk_ = 0;
  if (wasActive) { state_ = State::Fault; error_ = why; }
  else state_ = State::Offline;
}

void PrinterHost::fail(const std::string& why) {
  write("\nM108\nM104 S0\nM140 S0\nM107\n");
  queue_.clear(); waitingOk_ = false; waitingUser_ = false;
  state_ = State::Fault; error_ = why;
}

void PrinterHost::printerWasReset() {
  state_ = State::Offline; error_.clear(); queue_.clear(); rx_.clear();
  waitingOk_ = helloSent_ = waitingUser_ = false; hellos_ = extraOk_ = 0;
}

void PrinterHost::poll(uint32_t now) {
  if (state_ == State::Printing) worked_ += (uint32_t)(now - now_) * (speed / 100.0);
  now_ = now;
  if (state_ == State::Fault) return;

  if (state_ == State::Offline) {
    if (!helloSent_ || now - lastHello_ > 3000) {
      helloSent_ = true; lastHello_ = now; ++hellos_;
      write("\nM110 N0\n");                          // reset line numbering; answers "ok"
    }
    return;
  }

  if (waitingOk_) {
    if (now - lastRx_ > kSilenceMs) {
      if (++retries_ > kMaxRetries) { lost("printer stopped responding"); return; }
      // Marlin 2.1.3 silently drops a repeated line, so repeating cannot recover a lost "ok".
      // A line number from the future is never executed; it makes Marlin say which
      // line it wants: ours (it was lost) or the next one (only the "ok" was lost).
      lastRx_ = now;
      write(frame(lineNo_ + 2, "M105"));
    }
    return;
  }
  if (extraOk_ > 0) {                                // let the ok of an unnumbered line pass
    if (now - extraSince_ < 3000) return;
    extraOk_ = 0;
  }

  std::string cmd;
  if (!queue_.empty()) { cmd = queue_.front(); queue_.pop_front(); }
  else if (state_ == State::Printing) {
    for (;;) {
      std::string raw;
      if (!readLine(raw)) {
        if (state_ == State::Printing) finish();     // readLine may have called fail()
        return;
      }
      cmd = clean(raw);
      if (cmd.empty() || word(cmd) == "M110") continue;
      if (word(cmd) == "M73") {                      // for a display; this Marlin does not know it
        float r;
        if (param(cmd, 'R', r)) slicerTime((int)r);
        continue;
      }
      if (word(cmd) == "M600") {                     // colour change
        pause(); park(); filamentWanted_ = true;
        return;
      }
      if (cmd.size() > kMaxCmd) {
        if (word(cmd) == "M117" || word(cmd) == "M118") continue;
        fail("G-code line is too long"); return;
      }
      break;
    }
    limitLift(cmd);
    track(cmd);
  }
  else return;

  ++lineNo_;
  transmit(cmd, now);
}

void PrinterHost::slicerTime(int minutes) {
  if (minutes == left_) return;
  // The first value comes before heating, so real time is measured from the first change
  if (left_ >= 0 && leftStart_ < 0) { leftStart_ = minutes; workedStart_ = worked_; }
  left_ = minutes; workedLeft_ = worked_;
}

int PrinterHost::secondsLeft() const {
  if (left_ < 0) return -1;
  double ratio = 1, since = 0;                       // ratio: real time / slicer time
  if (leftStart_ >= 0) {
    const int done = leftStart_ - left_;
    if (done > 0) {
      const double real = std::min(3.0, std::max(0.5, (workedLeft_ - workedStart_) / (done * 60000.0)));
      ratio += (real - 1) * std::min(1.0, done / 10.0);   // trusted fully after 10 minutes
    }
    since = std::min((worked_ - workedLeft_) / 1000, 60 * ratio);  // count down until the next M73
  }
  return (int)(std::max(0.0, left_ * 60 * ratio - since) * 100 / std::max(speed, 1));
}

void PrinterHost::track(const std::string& cmd) {
  const std::string w = word(cmd);
  if (w == "G90") { absolute_ = true; eRelative_ = false; }      // in Marlin these two
  else if (w == "G91") { absolute_ = false; eRelative_ = true; }  // switch the extruder as well
  else if (w == "M82") eRelative_ = false;
  else if (w == "M83") eRelative_ = true;
  else if (w == "G28") { homed_ = true; zKnown_ = xKnown_ = yKnown_ = false; }
  else if (w == "G92") { float v; if (param(cmd, 'E', v)) e_ = v; else if (cmd == "G92") e_ = 0; }
  else if (w == "G0" || w == "G1" || w == "G2" || w == "G3") {
    float v;
    if (param(cmd, 'F', v)) feed_ = v;
    if (param(cmd, 'Z', v)) {
      if (absolute_) { z_ = v; zKnown_ = true; }
      else if (zKnown_) z_ += v;
    }
    if (param(cmd, 'X', v)) { if (absolute_) { x_ = v; xKnown_ = true; } else x_ += v; }
    if (param(cmd, 'Y', v)) { if (absolute_) { y_ = v; yKnown_ = true; } else y_ += v; }
    if (param(cmd, 'E', v)) e_ = eRelative_ ? e_ + v : v;
    if (zKnown_ && param(cmd, 'E', v) && (param(cmd, 'X', v) || param(cmd, 'Y', v))) printZ_ = std::max(printZ_, z_);
  }
}

void PrinterHost::receive(char c, uint32_t now) {
  if (c == '\n' || c == '\r') {
    if (!rx_.empty()) { std::string l; l.swap(rx_); onLine(l, now); }
  }
  else if (rx_.size() < 256) rx_ += c;
}

void PrinterHost::onLine(const std::string& l, uint32_t now) {
  lastRx_ = now;
  parseTemps(l);
  // Not worth showing: messages for a display, and the position that every G92 reports
  const bool noise = starts(l, "//action:notification") || (waitingOk_ && word(inFlight_) == "G92" && starts(l, "X:"));
  if (log && !noise && l != "ok" && !starts(l, "ok ") && !starts(l, "T:") && !starts(l, " T:") && !starts(l, "echo:busy")) log(l);

  if (has(l, "Printer halted") || has(l, "kill() called")) {
    queue_.clear(); waitingOk_ = false;
    state_ = State::Fault;
    if (error_.empty()) error_ = l;
    return;
  }
  if (state_ == State::Fault) {
    if (l == "start") printerWasReset();             // rebooted, so the fault is over
    return;
  }
  if (l == "start") { lost("printer restarted during the print"); return; }

  if (has(l, "busy: paused for user")) waitingUser_ = true;
  else if (starts(l, "Resend:")) resend_ = strtol(l.c_str() + 7, nullptr, 10);
  else if (l == "ok" || starts(l, "ok ")) onOk(now);
}

void PrinterHost::onOk(uint32_t now) {
  waitingUser_ = false;
  if (state_ == State::Offline) { if (helloSent_) connected(); return; }
  if (!waitingOk_) { if (extraOk_ > 0) --extraOk_; return; }
  if (resend_ >= 0 && resend_ != (int64_t)lineNo_ + 1) {
    if (resend_ != (int64_t)lineNo_) { fail("line numbers out of sync"); return; }
    if (++retries_ > kMaxRetries) { fail("too many serial errors"); return; }
    transmit(inFlight_, now);
    return;
  }
  // A plain ok, or a request for the next line: this one was received.
  resend_ = -1; retries_ = 0; waitingOk_ = false;
}

void PrinterHost::parseTemps(const std::string& l) {
  auto get = [&](const char* key, float& cur, float& tgt) {
    size_t p = l.find(key);
    if (p == std::string::npos) return;
    float a, b;
    if (sscanf(l.c_str() + p + strlen(key), "%f /%f", &a, &b) == 2) { cur = a; tgt = b; }
  };
  get("T:", hotend, hotendTarget);
  get("B:", bed, bedTarget);
}

bool PrinterHost::command(const std::string& line) {
  std::string c = clean(line);
  if (c.empty() || c.size() > kMaxCmd || c.find_first_of("\r\n") != std::string::npos) return false;
  if (word(c) == "M112") { emergencyStop(); return true; }
  // While printing, a manual move or mode change would ruin the part
  if (state_ != State::Idle && !(active() && c[0] == 'M')) return false;
  if (word(c) == "M110" || queue_.size() >= kMaxQueue) return false;
  push(c);
  return true;
}

bool PrinterHost::jog(const std::string& axes) {
  if (state_ != State::Idle || queue_.size() + 3 > kMaxQueue || axes.size() > 60) return false;
  push("G91"); push("G1 " + axes); push("G90");      // all or nothing: never leave relative mode on
  return true;
}

bool PrinterHost::startPrint() {
  if (state_ != State::Idle || !queue_.empty()) return false;
  absolute_ = true; zKnown_ = homed_ = false; lifted_ = false; printZ_ = 0;
  eRelative_ = xKnown_ = yKnown_ = parked_ = filamentWanted_ = levelReady_ = false; e_ = 0; feed_ = 0;
  left_ = leftStart_ = -1; worked_ = 0;
  if (speed != 100) push("M220 S100");               // left over from the previous print
  push("G90");
  state_ = State::Printing;
  return true;
}

void PrinterHost::lift() {
  lifted_ = zKnown_ && z_ > 0 && z_ <= 235;          // never lift into the top of the frame
  if (!lifted_) return;
  push("G90"); push(fmt("G1 Z%.3f F600", z_ + 10));
}

bool PrinterHost::pause() {
  if (state_ != State::Printing) return false;
  state_ = State::Paused;
  savedHotend_ = hotendTarget; savedBed_ = bedTarget;
  lift();
  return true;
}

bool PrinterHost::resume() {
  if (state_ != State::Paused) return false;
  // The idle timeout may have turned the heaters off during a long pause
  if (savedBed_ > 0) push(fmt("M190 S%.0f", savedBed_));
  if (savedHotend_ > 0) push(fmt("M109 S%.0f", savedHotend_));
  if (lifted_) {
    if (parked_) push(fmt("G1 X%.3f", x_) + fmt(" Y%.3f F3000", y_));
    push(fmt("G1 Z%.3f F600", z_));
    if (feed_ > 0) push(fmt("G1 F%.0f", feed_));
    if (!absolute_) push("G91");
    push(eRelative_ ? "M83" : "M82");                // the G90 of the lift has changed it
  }
  lifted_ = parked_ = filamentWanted_ = false;
  state_ = State::Printing;
  return true;
}

bool PrinterHost::cancel() {
  if (!active()) return false;
  queue_.clear();
  continueWait();                                    // leave a heating wait at once
  finish();
  return true;
}

float PrinterHost::parkZ() const {
  const float top = printZ_ > 0 ? printZ_ : z_;
  return std::max(top, std::min(top + kParkLift, kParkMaxZ));
}

// Slicers end a print by lifting the nozzle very high (Creality Print: 70 mm, or up to Z150).
void PrinterHost::limitLift(std::string& cmd) const {
  float v;
  const std::string w = word(cmd);
  if ((w != "G0" && w != "G1") || !absolute_ || printZ_ <= 0) return;
  if (!param(cmd, 'Z', v) || v <= parkZ() || param(cmd, 'E', v)) return;
  const size_t a = cmd.find('Z') + 1;
  const size_t b = cmd.find_first_not_of(" +-.0123456789", a);
  cmd = cmd.substr(0, a) + fmt("%.3f", parkZ()) + (b == std::string::npos ? "" : " " + cmd.substr(b));
}

void PrinterHost::parkMoves() {
  push("G90");
  push(fmt("G1 Z%.3f F600", std::max(z_ + 10, parkZ())));
  push(fmt("G1 X%.1f", kParkX) + fmt(" Y%.1f F3000", kParkY));
}

bool PrinterHost::park() {
  if (parked_) return true;
  if (!lifted_ || !homed_ || !xKnown_ || !yKnown_) return false;
  parkMoves();
  return parked_ = true;
}

void PrinterHost::feed(int mm, int speed) {          // relative; Marlin refuses more than 200 mm at once
  for (int left = abs(mm); left > 0; left -= 100) {
    push("G1 E" + std::to_string((mm < 0 ? -1 : 1) * std::min(left, 100)) + " F" + std::to_string(speed));
    push("M400");                                    // so that filamentStop() acts soon
  }
}

void PrinterHost::restoreExtruder() {
  if (state_ != State::Paused) { push("M82"); return; }
  push(eRelative_ ? "M83" : "M82");
  push(fmt("G92 E%.5f", e_));
}

bool PrinterHost::filament(Filament what, int temp) {
  if ((state_ != State::Idle && state_ != State::Paused) || working()) return false;
  if (temp == 0 && state_ == State::Paused) temp = (int)savedHotend_;
  if (temp < 170 || temp > 260) return false;
  if (state_ == State::Paused && !park()) return false;
  push("M109 S" + std::to_string(temp));
  push("M83");
  if (what == Filament::Unload) {
    feed(15, 180);                                   // melt the tip, then pull it out quickly
    feed(-30, 1500);
    feed(15 + 30 - 15 - kUnloadMm, 900);
  }
  else if (what == Filament::Load) { feed(kTubeMm, 900); feed(kLoadPurgeMm, 180); }
  else feed(kPurgeMm, 180);
  restoreExtruder();
  return true;
}

bool PrinterHost::filamentStop() {
  if (state_ != State::Idle && state_ != State::Paused) return false;
  if (!working()) return true;
  queue_.clear();
  continueWait();
  if (lifted_ && !parked_) { push("G90"); push(fmt("G1 Z%.3f F600", z_ + 10)); }
  if (parked_) parkMoves();                          // these may have been in the queue
  restoreExtruder();
  return true;
}

bool PrinterHost::level(int x, int y, bool low) {
  if (state_ != State::Idle || working() || x < 0 || x > 2 || y < 0 || y > 2) return false;
  if (!levelReady_ || now_ - lastLevel_ > kLevelMs) { push("M84 S600"); push("G28"); }
  push("G90");
  push("G1 Z5 F600");                                // never slide over the bed
  push(fmt("G1 X%.1f", kLevelNear + x * kLevelStep) + fmt(" Y%.1f F6000", kLevelNear + y * kLevelStep));
  if (low) push("G1 Z0 F300");
  push("M400");
  levelReady_ = true; lastLevel_ = now_;
  return true;
}

bool PrinterHost::levelDone() {
  if (state_ != State::Idle || working()) return false;
  if (levelReady_) {
    push("G90"); push(fmt("G1 Z%.0f F600", kParkLift));
    push(fmt("G1 X%.1f", kParkX) + fmt(" Y%.1f F3000", kParkY));
  }
  push("M84 S120"); push("M84");
  return true;
}

void PrinterHost::finish() {
  push("M104 S0"); push("M140 S0"); push("M107");
  push("G90");
  if (homed_ && zKnown_) {                           // otherwise the position is unknown: do not move
    push(fmt("G1 Z%.3f F600", parkZ()));   // up first, away from the part
    push(fmt("G1 X%.1f", kParkX) + fmt(" Y%.1f F3000", kParkY));
  }
  push("M84");                                       // motors off; Marlin finishes the moves first
  lifted_ = parked_ = filamentWanted_ = false;
  state_ = State::Idle;
}

void PrinterHost::continueWait() {
  if (state_ == State::Offline || state_ == State::Fault) return;
  write("M108\n");                                   // acts at once, but still answers "ok"
  ++extraOk_; extraSince_ = now_;
}

void PrinterHost::emergencyStop() {
  write("\nM112\n");
  queue_.clear(); waitingOk_ = false; waitingUser_ = false;
  state_ = State::Fault; error_ = "emergency stop";
}
