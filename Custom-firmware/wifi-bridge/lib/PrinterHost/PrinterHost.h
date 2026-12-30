#pragma once
// Marlin serial host. Plain C++ with no Arduino dependency, so it can be tested on a PC.
// Every line is sent with a number and a checksum; the next goes out only after "ok".
#include <cstdint>
#include <deque>
#include <functional>
#include <string>

class PrinterHost {
public:
  enum class State { Offline, Idle, Printing, Paused, Fault };

  std::function<void(const std::string&)> write;     // raw bytes to the printer
  std::function<bool(std::string&)>       readLine;  // next file line, false = end of file

  std::function<void(const std::string&)> log;       // optional: answers worth showing to the user

  void poll(uint32_t nowMs);                         // call often
  void receive(char c, uint32_t nowMs);              // every byte from the printer

  bool startPrint();                                 // readLine must be ready
  bool pause();
  bool resume();
  bool cancel();
  bool command(const std::string& line);             // manual G-code
  bool jog(const std::string& axes);                 // relative move, e.g. "X-10 F3000"
  // Bed levelling by hand: moves over one of 3 x 3 points (0..2 from the front left corner).
  // low = touch height for a sheet of paper, otherwise 5 mm above. Homes first when needed.
  bool level(int x, int y, bool low);
  bool levelDone();
  bool levelReady() const { return levelReady_; }
  // Filament change, when idle or paused. temp 0 = the temperature of the paused print.
  enum class Filament { Unload, Load, Purge };
  bool filament(Filament what, int temp);
  bool filamentStop();
  bool filamentWanted() const { return filamentWanted_; }   // the file asked for a change (M600)
  void continueWait();                               // M108: leave M0/M1 or a heating wait
  void emergencyStop();                              // M112
  void printerWasReset();                            // after a hardware reset
  void fail(const std::string& why);                 // stop streaming, try to turn heaters off

  State state() const { return state_; }
  static const char* name(State s);
  bool active() const { return state_ == State::Printing || state_ == State::Paused; }
  // Nothing is printing, queued or awaiting an answer
  bool quiet() const { return !active() && !waitingOk_ && queue_.empty(); }
  bool working() const { return waitingOk_ || !queue_.empty(); }
  const std::string& error() const { return error_; }
  bool waitingForUser() const { return waitingUser_; }
  float hotend = 0, hotendTarget = 0, bed = 0, bedTarget = 0;
  int fan = 0, speed = 100;                          // percent, as last sent to the printer

  // The slicer's estimate (M73 R), corrected by how fast this print really goes.
  // -1 when the file has no estimate.
  int secondsLeft() const;

  static std::string clean(const std::string& raw);  // strip comments and spaces
  static std::string frame(uint32_t n, const std::string& cmd);

private:
  static constexpr size_t   kMaxCmd = 80;            // Marlin's MAX_CMD_SIZE is 96 with N and *
  static constexpr size_t   kMaxQueue = 32;
  static constexpr uint32_t kSilenceMs = 10000;      // Marlin says "busy" every 2 s
  static constexpr int      kMaxRetries = 5;
  // Where the print is presented: nozzle at the left, bed forward (70 % of 235 mm)
  static constexpr float    kParkX = 0, kParkY = 164.5f, kParkLift = 20, kParkMaxZ = 245;
  static constexpr float    kLevelNear = 30, kLevelStep = 87.5f;       // 30, 117.5, 205 mm: close to the bed screws
  static constexpr uint32_t kLevelMs = 540000;                         // home again before the motors time out (600 s)
  // Bowden tube of the Ender-3: fast up to just before the nozzle, then slowly
  static constexpr int      kTubeMm = 370, kUnloadMm = 450, kLoadPurgeMm = 60, kPurgeMm = 20;

  void onLine(const std::string& l, uint32_t now);
  void onOk(uint32_t now);
  void parseTemps(const std::string& l);
  void track(const std::string& cmd);
  void transmit(const std::string& cmd, uint32_t now);
  void connected();
  void lost(const std::string& why);
  void push(const std::string& cmd) { queue_.push_back(cmd); }
  void lift();
  float parkZ() const;                               // a little above the print
  void limitLift(std::string& cmd) const;
  bool park();                                       // out of the way during a pause
  void parkMoves();
  void feed(int mm, int speed);
  void restoreExtruder();
  void finish();                                     // the same end for a finished and a cancelled print

  State state_ = State::Offline;
  std::string error_, rx_, inFlight_;
  std::deque<std::string> queue_;
  uint32_t lineNo_ = 0, lastRx_ = 0, lastHello_ = 0;
  bool waitingOk_ = false, helloSent_ = false, waitingUser_ = false;
  int64_t resend_ = -1;
  int retries_ = 0;
  int hellos_ = 0, extraOk_ = 0;                     // "ok"s owed for unnumbered lines
  uint32_t now_ = 0, extraSince_ = 0;

  void slicerTime(int minutes);
  int left_ = -1, leftStart_ = -1;                   // minutes: now, and at the first change
  double worked_ = 0, workedStart_ = 0, workedLeft_ = 0;  // printing time in ms, as if at 100% speed

  // Position state needed to pause and resume safely
  bool absolute_ = true, zKnown_ = false, homed_ = false, lifted_ = false;
  bool eRelative_ = false, xKnown_ = false, yKnown_ = false, parked_ = false;
  bool filamentWanted_ = false, levelReady_ = false;
  uint32_t lastLevel_ = 0;
  float x_ = 0, y_ = 0, e_ = 0;
  float printZ_ = 0;                                 // the highest point printed so far
  float z_ = 0, feed_ = 0, savedHotend_ = 0, savedBed_ = 0;
};
