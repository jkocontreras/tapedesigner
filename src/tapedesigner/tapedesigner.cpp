/*
 * Tapedesigner for the Carciofo.
 * The sound lives in engine.h; this file reads the panel and hands it over.
 * Usage guide: GUIA_RAPIDA.md (Spanish), GUIA_RAPIDA.en.md (English).
 *
 * Four modes (B2, short press, cycles through them; B1 is always Freeze):
 *   Delay      P1 Time       P2 Feedback  P3 Balance    P4 Position
 *              with Freeze (Feedback has no effect): P2 becomes the loop speed
 *   Grains     P1 Fragments  P2 Density   P3 Spread     P4 Position
 *   Grains 2   P1 Pitch      P2 Intervals P3 Shape      P4 Balance
 *   Tape       P1 Character  P2 Intensity P3 Tape Sat.  P4 Filter
 *
 * Buttons:
 *   B1: tap = Freeze; double tap = back to live and record a loop (another tap closes it);
 *       held 0.8 s = recalls the memory saved in flash.
 *   B2: short press = mode; held 3 s = erases the memory and the tape.
 *   B1 + B2 held 3 s: controls reset. B2 then B1: CV input mode.
 *   Buttons are read in the audio callback so no press is lost while the main loop
 *   writes the memory to flash.
 *
 * CV inputs (three modes):
 *   1: CV1 clock (locks after three even pulses), CV2 is added to Position.
 *   2: CV1 gate, CV2 place within the last 5 s of tape.
 *   3: CV1 gate, CV2 pitch (1 V/oct); Shape is the note envelope.
 *
 * Pots: the pot is the value, with a transition of about 150 ms when it moves. Pitch, loop
 * speed, Position and Filter use pickup: the value does not change until the pot
 * passes through it.
 *
 * Freeze: loop speed starts at x1 forward each time it is engaged; STOP at the center,
 * reverse toward the left, x2 at the extremes. Grains are born where the loop is.
 *
 * LED: mode color; white when Pitch, speed, Intervals or Filter are at their original
 * or neutral value; steady violet with the speed at STOP; white flashes while the
 * memory is being saved.
 *
 */
#include <cmath>
#include <cstdint>

#include "../../lib/carciofo.h"
#include "../../lib/settings.h"
#include "util/CpuLoadMeter.h"
#include "daisysp.h"
// Grains that can sound at once on the module (the engine supports 32).
#define TAPEDESIGNER_ACTIVE_LIMIT 20
// Volume difference between the sides of each grain at the edge of Spread
// (the engine default is 0.35, which is what Max uses).
#define TAPEDESIGNER_PAN_LEVEL 0.7f
#include "engine.h"

using namespace daisy;
using namespace carciofo;

static Carciofo hw;
static daisy::CpuLoadMeter cpu;
static tapedesigner::Engine engine;
static float DSY_SDRAM_BSS tape_l[tapedesigner::kTapeLength];
static float DSY_SDRAM_BSS tape_r[tapedesigner::kTapeLength];

enum Mode { MODE_DELAY = 0, MODE_GRANOS = 1, MODE_GRANOS2 = 2, MODE_CINTA = 3, kNumModes = 4 };

// The main loop owns the controls; the callback only reads them.
static tapedesigner::Params sParams;
static volatile bool sErase = false;
static volatile int sClockTicks = 0;
static volatile bool sFrozen = false;
// Loop memory (2026-11-30): the callback requests, the main loop saves to flash.
static volatile float sLoopSamples = 0.f;  // length of the hand-recorded loop (0: given by Time)
static volatile bool sSnapRequest = false;  // copy the tape in order to save it
static volatile double sSnapHead = 0.0;     // where the record head was
static const size_t kMemFrames = 10 * 48000;  // what the memory stores: 10 s
static volatile float sSnapLoop = 0.f;      // length of the hand-recorded loop, to save it
static volatile bool sRecall = false;       // load the memory into the tape and freeze
static volatile bool sWipe = false;         // erase the memory
static volatile bool sMute = false, sMuted = false;  // the main loop works on the engine
// CV input mode (B2 then B1): 0 clock + Position, 1 gate + place
// (microsampling keyboard), 2 gate + pitch (tuned keyboard, 1 V/oct).
enum CvMode { CVMODE_CLOCK = 0, CVMODE_GATE_PLACE = 1, CVMODE_GATE_PITCH = 2, kNumCvModes = 3 };
static int cvMode = CVMODE_CLOCK;
static uint32_t cvFlashStart = 0, cvFlashUntil = 0;
static volatile bool sGateHigh = false;   // written by the main loop, read by the callback
static volatile float sGatePlace = 0.5f;  // place within the span for the gate (0..1)
// From the callback to the main loop (for the LED).
static volatile float sMeterIn = 0.f;
static volatile float sMeterOut = 0.f;

// The 15 values, one per parameter. Each mode spreads four of them over the
// pots; the ones that repeat (Position, Balance, Time, Feedback) share a value.
enum Param {
  P_TIME, P_FEEDBACK, P_BALANCE, P_TAPE,
  P_FRAGMENTS, P_DENSITY, P_PITCH, P_SPREAD,
  P_CHARACTER, P_ACCIDENTS, P_INTERVALS, P_POSITION,
  P_LOOPSPEED, P_SHAPE, P_FILTER, P_COUNT
};
static float param[P_COUNT] = {0.6f, 0.4f, 0.5f, 0.3f,   // time feedback balance tape
                               0.4f, 0.75f, 0.5f, 0.5f,  // fragments density pitch spread
                               0.0f, 0.0f, 0.5f, 0.5f,   // character accidents intervals position
                               0.75f,                    // Freeze loop speed (x1)
                               2.f / 3.f,                // grain shape: triangle
                               0.5f};                    // filtro: neutral
static const int kNewParams = 2;  // the last two did not exist in settings saved before

// Which parameter each pot carries, per layout: the four modes and Delay with Freeze.
static const int kLayout[5][4] = {
    {P_TIME, P_FEEDBACK, P_BALANCE, P_POSITION},
    {P_FRAGMENTS, P_DENSITY, P_SPREAD, P_POSITION},
    {P_PITCH, P_INTERVALS, P_SHAPE, P_BALANCE},
    {P_CHARACTER, P_ACCIDENTS, P_TAPE, P_FILTER},
    // Delay with Freeze: Feedback has no effect, so its pot carries the loop speed.
    {P_TIME, P_LOOPSPEED, P_BALANCE, P_POSITION}};
static int layout = 0;

// Anchors: when the mode changes, each pot stays inactive until it moves 1.5 %
// away from where it was; from there it is the value (2026-11-30; it used to scale,
// which left dead stretches of travel when value and pot did not match).
static float anchorPot[4] = {0, 0, 0, 0};
static const float kDead = 0.004f;  // dead zone for pots and CV (ADC noise)
static float potFilt[4] = {0, 0, 0, 0};    // lectura suavizada
static float potSmooth[4] = {0, 0, 0, 0};  // with dead zone: does not jitter
static float cv2Filt = 0.f, cv2Latch = 0.f;

// Follows the input only when it moves farther than the dead zone. A still pot
// does not move; in Freeze, a tiny Position tremor would be heard as
// tape drag.
static float Latch(float held, float in) {
  float d = in - held;
  if (d > kDead) return held + d - kDead;
  if (d < -kDead) return held + d + kDead;
  return held;
}
static bool touched[4] = {false, false, false, false};
// Pickup: Pitch, loop speed, Position and Filter have a center with a
// meaning (original pitch, STOP, the moment of the freeze, neutral). The value does not
// change until the pot passes through it; from there the pot is the value.
static bool caught[4] = {false, false, false, false};
static bool IsPickup(int p) {
  return p == P_PITCH || p == P_LOOPSPEED || p == P_POSITION || p == P_FILTER;
}
static int mode = MODE_DELAY;

static const uint32_t kTapMaxMs = 400;
static const uint32_t kLedHoldMs = 3000;
static uint32_t lastTouch = 0;  // when a pot last moved (LED)
static const uint32_t kModeShowMs = 1500;
static const float kMoveEps = 0.015f;
static const float kClip = 0.89f;  // -1 dBFS

// Loop speed for the pot position (-1..1): STOP at the center, direction
// horario positivo (adelante), antihorario negativo (reversa),
// x1 halfway to each side (it catches a little), x2 at the end.
static float Varispeed(float knob) {
  knob = Clamp(knob, -1.f, 1.f);
  float speed = 2.f * knob;
  if (fabsf(fabsf(speed) - 1.f) < 0.06f) speed = speed > 0.f ? 1.f : -1.f;
  if (fabsf(speed) < 0.06f) speed = 0.f;  // STOP catches a little: easy to find by hand
  return speed;
}

static void Anchor() {
  for (int i = 0; i < 4; i++) {
    anchorPot[i] = potSmooth[i];
    touched[i] = false;
    caught[i] = false;
  }
  // When the layout changes, the LED forgets the last pot moved: in Loop the
  // face color shows, and the white of x1 only appears when the pot moves.
  lastTouch = 0;
}

static uint32_t modeShowUntil = 0;

static int LayoutNow() {
  if (mode == MODE_DELAY && sFrozen) return 4;
  return mode;
}

// If the layout changes (another mode, or Freeze in Delay), the pots realign
// with the scaling again, without jumps.
static void RefreshLayout() {
  int l = LayoutNow();
  if (l != layout) {
    layout = l;
    Anchor();
  }
}

static void SetMode(int m, uint32_t now) {
  if (m == mode) return;
  mode = m;
  layout = LayoutNow();
  Anchor();
  modeShowUntil = now + kModeShowMs;
}

static void ReadPots() {
  static uint32_t lastRead = 0;
  const uint32_t nowMs = System::GetNow();
  uint32_t dt = nowMs - lastRead;
  lastRead = nowMs;
  if (dt < 1) dt = 1;
  if (dt > 100) dt = 100;
  const float glide = 1.f - expf(-static_cast<float>(dt) / 50.f);
  for (int i = 0; i < 4; i++) {
    float raw = hw.GetPot(static_cast<Pot>(i));
    potFilt[i] += 0.1f * (raw - potFilt[i]);
    potSmooth[i] = Latch(potSmooth[i], potFilt[i]);
    float p = potSmooth[i];
    if (!touched[i] && fabsf(p - anchorPot[i]) > kMoveEps) touched[i] = true;
    const int id = kLayout[layout][i];
    if (touched[i] && IsPickup(id)) {
      const float v = param[id];
      if (!caught[i] && ((anchorPot[i] - v) * (p - v) <= 0.f || fabsf(p - v) < kMoveEps))
        caught[i] = true;
      if (caught[i]) param[id] = Clamp(p, 0.f, 1.f);
    } else if (touched[i]) {
      // The pot is the value (2026-11-30). Once it moves, the value goes to its
      // position with a transition of about 150 ms so a jump does not click.
      const float target = Clamp(p, 0.f, 1.f);
      param[id] = fabsf(target - param[id]) < 0.0005f ? target : param[id] + glide * (target - param[id]);
    }
  }
}

// Pitch of the grains: the pot center (0 semitones, the original pitch)
// catches a little, so it can be found by hand.
static const float kPitchCatch = 0.02f;
static float PitchValue() {
  return fabsf(param[P_PITCH] - 0.5f) < kPitchCatch ? 0.5f : param[P_PITCH];
}
static bool PitchAtOriginal() { return PitchValue() == 0.5f; }
static bool LoopAtOriginal() { return Varispeed(param[P_LOOPSPEED] * 2.f - 1.f) == 1.f; }
static bool LoopStopped() { return Varispeed(param[P_LOOPSPEED] * 2.f - 1.f) == 0.f; }

static void BuildParams(tapedesigner::Params* p) {
  p->time = param[P_TIME];
  // A pot does not reach exactly 0: the first 3 % of travel is 0, and from there
  // it rises evenly to 1, so the minimum leaves no feedback.
  p->feedback = fmaxf(0.f, (param[P_FEEDBACK] - 0.03f) / 0.97f);
  // A pot does not reach exactly 0 or 1: at 0.99 the echo stays at -40 dB below the
  // grains. The last 3 % on each side equal the extreme, without jumps.
  p->balance = Clamp((param[P_BALANCE] - 0.03f) / 0.94f, 0.f, 1.f);
  // A step (an S&H) passes at once: the filter only smooths noise, because
  // its tail reached the engine as many small jumps and sounded like noise.
  const float cv2Raw = hw.GetCv(CV_2);
  if (fabsf(cv2Raw - cv2Filt) > 0.03f) cv2Filt = cv2Raw;
  else cv2Filt += 0.1f * (cv2Raw - cv2Filt);
  cv2Latch = Latch(cv2Latch, cv2Filt);
  // In clock mode, CV2 is added to Position; in the gate modes, CV2 is
  // the place or the pitch and Position is just the pot.
  const float pos = Clamp(param[P_POSITION] + (cvMode == CVMODE_CLOCK ? cv2Latch * 0.5f : 0.f), 0.f, 1.f);
  p->position = pos;
  p->position_pot = Clamp(param[P_POSITION], 0.f, 1.f);
  p->reverse = false;
  p->fragments = param[P_FRAGMENTS];
  p->intervals = param[P_INTERVALS];
  p->character = param[P_CHARACTER];
  p->tape_sat = param[P_TAPE];
  p->pitch = PitchValue() * 24.f - 12.f;
  p->keys_only = cvMode != CVMODE_CLOCK;
  p->place_seconds = cvMode == CVMODE_GATE_PLACE ? 5.f : 0.f;
  if (cvMode == CVMODE_GATE_PITCH) {
    // 1 V/oct, 2 V is the original pitch (CV 0 to 5 V): from -24 to +36 semitones,
    // rounded to the semitone (a keyboard sends notes, and this cleans up the noise).
    float semis = roundf((hw.GetCv(CV_2) * 5.f - 2.f) * 12.f);
    semis = Clamp(semis, -24.f, 36.f);
    p->pitch += semis;
  } else if (cvMode == CVMODE_GATE_PLACE) {
    // 0 to 5 V covers the whole span; each semitone is 1/60 of the span.
  }
  p->density = param[P_DENSITY];
  // A pot does not reach exactly 0: below 3 % it counts as 0, so Spread
  // can really be zero (grains that repeat identically).
  p->spread = param[P_SPREAD] < 0.03f ? 0.f : param[P_SPREAD];
  p->accidents = param[P_ACCIDENTS];
  p->wet = 1.f;  // the module outputs 100 % effect
  p->pad = false;
  p->loop_speed = Varispeed(param[P_LOOPSPEED] * 2.f - 1.f);
  p->grain_shape = Clamp(param[P_SHAPE], 0.f, 1.f);
  p->note_env = -1.f;
  if (cvMode == CVMODE_GATE_PITCH) {
    // Pad mode: Shape is the note envelope (attack on the left,
    // decay on the right) and the grains always use the soft bell.
    p->note_env = Clamp(param[P_SHAPE], 0.f, 1.f);
    p->grain_shape = 2.f / 3.f;
  }
  p->filter = Clamp(param[P_FILTER], 0.f, 1.f);
}

// Clock: rising edge on CV1, as in Eco.
static float clockBaseline = 0.5f;
static bool clockArmed = false;
static int bootSettle = 200;
static const float kTrigRise = 0.20f;
static const float kTrigRearm = 0.07f;

static void PollClock() {
  float cv = hw.GetCv(CV_1);
  if (bootSettle > 0) {
    bootSettle--;
    clockBaseline += 0.2f * (cv - clockBaseline);
    return;
  }
  if (!clockArmed) {
    clockBaseline += 0.02f * (cv - clockBaseline);
    if (cv > clockBaseline + kTrigRise) {
      clockArmed = true;
      sClockTicks = sClockTicks + 1;
    }
  } else if (cv < clockBaseline + kTrigRearm) {
    clockArmed = false;
  }
}

// Gate from a keyboard (Keystep): rises above 1.5 V and falls below 1 V, with hysteresis.
// The gate waits 2 ms after it rises, so the note CV has already
// settled, and then fixes the place (mode 2) with the CV read unfiltered: 0 to
// 3 V (the 3 octaves of a Keystep) cover the last 5 s of tape.
static void PollGate(uint32_t now) {
  static uint32_t riseAt = 0;
  static bool rising = false;
  const float cv = hw.GetCv(CV_1);
  if (cv < 0.20f) {
    rising = false;
    sGateHigh = false;
  } else if (!sGateHigh && cv > 0.30f) {
    if (!rising) {
      rising = true;
      riseAt = now;
    }
    if (now - riseAt >= 2) {
      sGatePlace = cvMode == CVMODE_GATE_PLACE
                       ? Clamp(roundf(hw.GetCv(CV_2) * 5.f * 12.f) / 36.f, 0.f, 1.f)
                       : 0.5f;
      sGateHigh = true;
      rising = false;
    }
  }
}

// ---------------------------------------------------------------------------
// Settings that survive power-off: the 15 parameter values.
// Holding both buttons at power-on restores factory values.
// ---------------------------------------------------------------------------
struct Saved {
  float v[16];
  bool operator==(const Saved& o) const { return SameKnobs(v, o.v, 16); }
};
static Settings<Saved> settings;

static void LoadSettings() {
  Saved d;
  for (int i = 0; i < 16; i++) d.v[i] = i < P_COUNT ? param[i] : 0.f;
  settings.Init(hw, SLOT_TAPEDESIGNER, 4, d);
  const Saved& s = settings.Get();
  for (int i = 0; i < P_COUNT; i++) {
    // Settings saved before Shape and Filter carry 0 in those places:
    // the factory value is used.
    if (i >= P_COUNT - kNewParams && s.v[i] == 0.f) continue;
    param[i] = ValidKnob(s.v[i], param[i]);
  }
}

static void SaveSettings() {
#ifdef NO_SAVE
  return;  // test build: settings are not saved to flash
#endif
  Saved& s = settings.Get();
  for (int i = 0; i < P_COUNT; i++) s.v[i] = param[i];
  settings.Process();
}

// ---------------------------------------------------------------------------
// Botones
// ---------------------------------------------------------------------------
static bool frozen = false;
static bool frozenBefore = false;

static bool b1Down = false, b2Down = false;
static uint32_t b1Start = 0, b2Start = 0;
static bool b1Other = false, b2Other = false;  // the other button was pressed during this one
static bool b1Long = false, b2Long = false;    // the long gesture already happened
static uint32_t eraseFlashUntil = 0;  // the tape was just erased
static bool resetDone = false;         // the B1+B2 reset already happened in this gesture
static const uint32_t kResetMs = 3000;
static const uint32_t kDoubleClickMs = 300;  // two B1 taps this close together: record a loop
static const uint32_t kRecallMs = 800;       // B1 held: recalls the memory
static const uint32_t kWipeMs = 3000;        // B2 held: erases the memory and the tape
static uint32_t lastB1Click = 0;
static bool recording = false;               // grabando un loop a mano
static double recStartHead = 0.0;
static bool pendingSnap = false;             // a new freeze waits for B1 to be released
static uint32_t lastButtonEvent = 0;
static uint32_t recallFlashUntil = 0, emptyFlashUntil = 0;
// Memory saving: 0 nothing, 1 copying or waiting for quiet, 2 erasing/writing flash.
static volatile uint8_t memPhase = 0;

// Reset of all controls (B1 and B2 held 3 s): all parameters
// to 0, except those whose neutral value is elsewhere (Pitch, Intervals
// and Filter at the center, loop speed at x1). Leaves Freeze and
// the CV inputs return to clock mode. The tape is not erased.
static void ResetControls(uint32_t now) {
  for (int i = 0; i < P_COUNT; i++) param[i] = 0.f;
  param[P_PITCH] = 0.5f;
  param[P_INTERVALS] = 0.5f;
  param[P_FILTER] = 0.5f;
  param[P_LOOPSPEED] = 0.75f;
  frozen = false;
  sFrozen = false;
  recording = false;
  sLoopSamples = 0.f;
  pendingSnap = false;
  cvMode = CVMODE_CLOCK;
  sGateHigh = false;
  bootSettle = 50;
  clockArmed = false;
  RefreshLayout();
  Anchor();
}
// A hand-recorded loop ends: it lasts as long as passed since the second tap. With
// clock, it is rounded to whole pulses.
static void EndRecording() {
  double n = engine.TapeHead() - recStartHead;
  const float period = engine.ClockPeriod();
  if (period > 0.f) {
    double pulses = floor(n / period + 0.5);
    if (pulses < 1.0) pulses = 1.0;
    n = pulses * period;
  }
  double most = engine.TapeAvailable() - 512.0;
  if (most > static_cast<double>(kMemFrames)) most = static_cast<double>(kMemFrames);  // fits in the memory
  if (n > most) n = most;
  if (n < 4800.0) n = 4800.0;  // 0,1 s
  recording = false;
  sLoopSamples = static_cast<float>(n);
  frozen = true;
  sFrozen = true;
  param[P_LOOPSPEED] = 0.75f;
  sSnapHead = engine.TapeHead();
  sSnapLoop = static_cast<float>(n);
  sSnapRequest = true;
}

// Runs in the audio callback, at 1 kHz regardless of what the main
// loop does (it stops for about 300 ms while erasing flash).
static void PollButtons(uint32_t now) {
  Switch& b1 = hw.button[BUTTON_1];
  Switch& b2 = hw.button[BUTTON_2];
  b1.Debounce();
  b2.Debounce();

  if (b1.RisingEdge()) {
    b1Down = true;
    b1Start = now;
    b1Other = b2Down;
    b1Long = false;
    resetDone = false;
    lastButtonEvent = now;
    if (b2Down) b2Other = true;
    // B2 then B1: changes the CV input mode, immediately. B1 does not
    // change Freeze and B2 does not change mode on release.
    if (b2Down && !b2Long) {
      cvMode = (cvMode + 1) % kNumCvModes;
      sGateHigh = false;
      bootSettle = 50;  // the clock measures its rest level again
      clockArmed = false;
      cvFlashStart = now;
      cvFlashUntil = now + 1200;
      b1Long = b2Long = true;
    }
    frozenBefore = frozen;  // to restore Freeze if the gesture turns out to be a hold
    if (!b2Down && !b1Long) {
      if (recording) {
        EndRecording();  // the tap that closes the loop
        b1Long = true;
      } else if (lastB1Click != 0 && now - lastB1Click < kDoubleClickMs) {
        // Doble toque: vuelve a vivo y empieza a grabar un loop.
        frozen = false;
        sFrozen = false;
        sLoopSamples = 0.f;
        pendingSnap = false;
        recording = true;
        recStartHead = engine.TapeHead();
        lastB1Click = 0;
        b1Long = true;
      } else {
        frozen = !frozen;  // freeze acts on press
        sFrozen = frozen;
        sLoopSamples = 0.f;
        lastB1Click = now;
        if (frozen) {
          // Loop speed starts at x1 forward each time it is engaged.
          param[P_LOOPSPEED] = 0.75f;
          pendingSnap = true;  // saved on release, unless it is a hold
        }
      }
    }
  }
  if (b2.RisingEdge()) {
    b2Down = true;
    b2Start = now;
    b2Other = b1Down;
    b2Long = false;
    resetDone = false;
    lastButtonEvent = now;
    if (b1Down) b1Other = true;
  }

  // B1 held, alone: recalls the memory (the Freeze from the tap is restored).
  if (b1Down && !b1Long && !b1Other && b1.Pressed() && now - b1Start >= kRecallMs) {
    frozen = frozenBefore;
    sFrozen = frozen;
    pendingSnap = false;
    lastB1Click = 0;
    sRecall = true;  // the main loop loads and freezes
    b1Long = true;
  }
  // B2 held 3 s, alone: erases the memory and the tape.
  if (b2Down && !b2Long && !b2Other && b2.Pressed() && now - b2Start >= kWipeMs) {
    frozen = false;
    sFrozen = false;
    recording = false;
    sLoopSamples = 0.f;
    pendingSnap = false;
    sWipe = true;
    sErase = true;
    b2Long = true;
    eraseFlashUntil = now + 400;
  }
  // B1 and B2 held 3 s: reset of all controls.
  if (b1Down && b2Down && !resetDone && b1.Pressed() && b2.Pressed() &&
      now - (b1Start > b2Start ? b1Start : b2Start) >= kResetMs) {
    ResetControls(now);
    resetDone = true;
    b1Long = b2Long = true;
    cvFlashStart = now;
    cvFlashUntil = now + 600;
  }
  // B2, short press and alone: changes mode.
  if (b2.FallingEdge() && !b2Long && !b2Other && now - b2Start < kTapMaxMs) {
    SetMode((mode + 1) % kNumModes, now);
  }

  if (b1.FallingEdge()) {
    b1Down = false;
    lastButtonEvent = now;
    if (pendingSnap && frozen) {
      sSnapHead = engine.TapeHead();
      sSnapLoop = 0.f;
      sSnapRequest = true;
    }
    pendingSnap = false;
  }
  if (b2.FallingEdge()) {
    b2Down = false;
    lastButtonEvent = now;
  }
}

// ---------------------------------------------------------------------------
// LED
// ---------------------------------------------------------------------------
static void HsvToRgb(float h, float s, float v, float* r, float* g, float* b) {
  h = h - floorf(h);
  float c = v * s, hh = h * 6.f;
  float x = c * (1.f - fabsf(fmodf(hh, 2.f) - 1.f)), m = v - c;
  float rr = 0, gg = 0, bb = 0;
  if (hh < 1) { rr = c; gg = x; }
  else if (hh < 2) { rr = x; gg = c; }
  else if (hh < 3) { gg = c; bb = x; }
  else if (hh < 4) { gg = x; bb = c; }
  else if (hh < 5) { rr = x; bb = c; }
  else { rr = c; bb = x; }
  *r = rr + m; *g = gg + m; *b = bb + m;
}

// Families: Delay warm, Grains from blue to turquoise, Grains 2 from turquoise to
// green, Tape from violet to pink.
static float FamilyHue(int m, float t) {
  switch (m) {
    case MODE_DELAY: return 0.16f - 0.12f * t;     // amarillo -> naranjo rojizo
    case MODE_GRANOS: return 0.62f - 0.12f * t;    // azul -> turquesa
    case MODE_GRANOS2: return 0.50f - 0.17f * t;   // turquesa -> verde
    default: return 0.78f + 0.17f * t;             // violeta -> rosa
  }
}

// One color per character, in the engine order (Clean, Magnetic, Falted, Cutted,
// Mechanic, Elastic, Twisted, Degraded, Digital), alternating cool and warm between
// neighbors so they can be told apart when moving from one to the next. Clean, white.
static void CharacterColor(int a, float v, float* r, float* g, float* b) {
  static const float kHue[tapedesigner::kNumAlgorithms] = {
      0.f,     // Clean: blanco
      0.06f,   // Magnetic: orange (warm)
      0.48f,   // Falted: turquoise (cool)
      0.16f,   // Cutted: yellow (warm)
      0.76f,   // Mechanic: violet (cool)
      0.95f,   // Elastic: pink (warm, pastel)
      0.33f,   // Twisted: green (cool)
      0.86f,   // Degraded: magenta (warm)
      0.62f};  // Digital: blue (cool)
  static const float kSat[tapedesigner::kNumAlgorithms] = {0.f, 1.f, 1.f, 1.f, 1.f, 0.55f, 1.f, 1.f, 1.f};
  if (a < 0 || a >= tapedesigner::kNumAlgorithms) a = 0;
  HsvToRgb(kHue[a], kSat[a], v, r, g, b);
}

static uint32_t zoneFlashUntil = 0;
static int lastAlgorithm = 0;
static float vu = 0.f;  // VU with fast attack and slow decay

static void UpdateLed(uint32_t now) {
  float r = 0, g = 0, b = 0;
  int alg = engine.algorithm();
  if (alg != lastAlgorithm) {
    lastAlgorithm = alg;
    zoneFlashUntil = now + 150;
  }
  int which = 0;
  // A pot counts as moved when it is 1 % away from where it was the last
  // time, so a very slow turn is noticed too.
  static float ref[4] = {0, 0, 0, 0};
  for (int i = 0; i < 4; i++)
    if (touched[i] && fabsf(potSmooth[i] - ref[i]) > 0.01f) {
      lastTouch = now;
      which = i;
      ref[i] = potSmooth[i];
    }
  for (int i = 0; i < 4; i++)
    if (!touched[i]) ref[i] = potSmooth[i];
  static int lastWhich = 0;
  if (now == lastTouch) lastWhich = which;
  // With Freeze the breathing returns soon: the color of the pot being moved
  // lasts 0.5 s after the last turn, and the mode color 0.5 s (2026-11-29).
  const bool quick = frozen;
  const bool any = lastTouch != 0 && now - lastTouch < (quick ? 500u : kLedHoldMs);
  which = lastWhich;

  const float outLevel = sMeterOut, inLevel = sMeterIn;
  const float level = inLevel;
  vu = level > vu ? level : vu + 0.08f * (level - vu);

  // Erase countdown, in red that blinks faster and faster.
  const bool erasing = b2Down && !b2Other && !b2Long && now - b2Start > 300;
  const bool resetting = b1Down && b2Down && !resetDone &&
                         now - (b1Start > b2Start ? b1Start : b2Start) > 500;
  const uint32_t eraseSince = b2Start;
  const float eraseTotal = kWipeMs;

  if (resetting) {
    // Reset countdown: white that blinks faster and faster.
    const uint32_t since = now - (b1Start > b2Start ? b1Start : b2Start);
    const float t = static_cast<float>(since) / kResetMs;
    const float f = 4.f + t * t * 14.f;
    r = g = b = sinf(6.2831853f * f * since / 1000.f) > 0.f ? 0.8f : 0.f;
  } else if (erasing) {
    float t = static_cast<float>(now - eraseSince) / eraseTotal;
    float f = 6.f + t * t * 14.f;  // red only, fast, and faster toward the end
    r = sinf(6.2831853f * f * (now - eraseSince) / 1000.f) > 0.f ? 1.f : 0.f;
  } else if (now < eraseFlashUntil) {
    // just erased: off for a moment
  } else if (recording) {
    // Recording a loop: red that breathes, once per second.
    r = 0.15f + 0.85f * (0.5f + 0.5f * sinf(6.2831853f * now / 1000.f));
  } else if (now < recallFlashUntil) {
    g = 1.f;  // the memory was loaded
  } else if (now < emptyFlashUntil) {
    // No hay memoria: dos destellos naranjos.
    if ((emptyFlashUntil - now) % 300 < 150) { r = 1.f; g = 0.35f; }
  } else if (now < cvFlashUntil) {
    // CV input mode change: flashes 1, 2 or 3 times, each mode
    // with its color: 1 green (clock + Position), 2 magenta (gate + place), 3 cyan
    // (gate + pitch).
    static const float kCvHue[kNumCvModes] = {0.33f, 0.85f, 0.50f};
    const uint32_t t = now - cvFlashStart;
    if (t / 300 < static_cast<uint32_t>(cvMode + 1) && t % 300 < 150)
      HsvToRgb(kCvHue[cvMode], 1.f, 0.8f, &r, &g, &b);
  } else if (outLevel > kClip) {
    r = 0.9f;  // saturation warning
  } else if (now < modeShowUntil && (!quick || modeShowUntil - now > kModeShowMs - 500)) {
    float t = 0.5f;
    HsvToRgb(FamilyHue(mode, t), 1.f, 0.6f, &r, &g, &b);
  } else if (any && mode == MODE_CINTA && which == 0) {
    // Character: a fixed color per character and a white flash when it changes.
    // Each character has a very different color. Being momentary, they are not
    // confused with the mode color.
    if (now < zoneFlashUntil) {
      r = g = b = 1.f;
    } else if (alg == tapedesigner::kClean) {
      r = g = b = 0.15f;
    } else {
      CharacterColor(alg, 0.8f, &r, &g, &b);
    }
  } else if (any && mode == MODE_CINTA && which == 1) {
    // Accidents: intensifies the color of the active character; at 0, almost off.
    float v = param[P_ACCIDENTS];
    CharacterColor(alg, v < 0.01f ? 0.02f : 0.1f + 0.9f * v, &r, &g, &b);
    if (alg == tapedesigner::kClean) r = g = b = v < 0.01f ? 0.02f : 0.1f + 0.9f * v;
  } else if (any && ((kLayout[layout][which] == P_PITCH && PitchAtOriginal()) ||
                     (kLayout[layout][which] == P_LOOPSPEED && LoopAtOriginal()) ||
                     (kLayout[layout][which] == P_FILTER && fabsf(param[P_FILTER] - 0.5f) < 0.02f) ||
                     (kLayout[layout][which] == P_INTERVALS && fabsf(param[P_INTERVALS] - 0.5f) < 0.02f))) {
    r = g = b = 1.f;  // Pitch or speed at the original value, filter and Intervals neutral
  } else if (any && kLayout[layout][which] == P_LOOPSPEED && LoopStopped()) {
    // STOP: violeta fijo, sin respirar.
    r = 0.35f; g = 0.07f; b = 0.63f;
  } else if (any) {
    HsvToRgb(FamilyHue(mode, param[kLayout[layout][which]]), 1.f, 0.6f, &r, &g, &b);
  } else if (frozen && LoopStopped()) {
    // Freeze with the speed at STOP: steady violet, no breathing, to show that the loop is not advancing.
    r = 0.35f; g = 0.07f; b = 0.63f;
  } else if (frozen) {
    // Freeze: breathes from violet to yellow. The rate follows the length of the
    // fragments, between 0.3 and 4 s per cycle so it can be seen.
    float period = tapedesigner::FragmentSeconds(param[P_FRAGMENTS], true);
    period = Clamp(period, 0.3f, 4.f);
    float t = 0.5f + 0.5f * sinf(6.2831853f * (now * 0.001f) / period);
    r = (0.5f + 0.4f * t) * 0.7f;
    g = (0.1f + 0.6f * t) * 0.7f;
    b = (0.9f - 0.9f * t) * 0.7f;
  } else if (mode != MODE_DELAY) {
    // Grains, Grains 2 and Tape at rest: the mode color, dim, to know
    // which one is active.
    HsvToRgb(FamilyHue(mode, 0.5f), 1.f, 0.10f, &r, &g, &b);
  } else {
    // Input VU: yellow, orange near -6 dBFS, red near clipping.
    float lv = fminf(1.f, vu);
    float hue = lv < 0.5f ? 0.15f : (lv < kClip ? 0.15f - 0.09f * (lv - 0.5f) / (kClip - 0.5f) : 0.f);
    float v = lv < 0.01f ? 0.03f : 0.06f + 0.8f * lv;  // no signal, dim yellow
    HsvToRgb(hue, 1.f, v, &r, &g, &b);
  }
  if (memPhase != 0 && !erasing && !resetting && !recording) {
    // Saving the loop memory: one white flash every 1.5 s while copying
    // or waiting for quiet, and two flashes in a row while writing flash. It turns off
    // when done: from then on the module can be powered off.
    const uint32_t t = now % 1500;
    const bool blip = memPhase == 1 ? t < 100 : (t < 100 || (t >= 220 && t < 320));
    if (blip) r = g = b = 0.6f;
  }
#ifdef CPU_LED
  // Measurement version: the LED is the normal one, and every second a flash of
  // 120 ms shows the load PEAK of the previous second, which is the one that
  // makes it crackle (a block that takes longer than it lasts): green below 50 %,
  // yellow below 75 %, orange below 90 %, red below 100 %, magenta if it goes past
  // 100 % (the block did not arrive in time).
  static uint32_t lastReset = 0;
  static float peak = 0.f;
  if (now - lastReset >= 1000) {
    float m = cpu.GetMaxCpuLoad();
    peak = (m == m) ? m : 0.f;
    cpu.Reset();
    lastReset = now;
  }
  if (now % 1000 < 120) {
    if (peak < 0.5f) { r = 0.f; g = 0.5f; b = 0.f; }
    else if (peak < 0.75f) { r = 0.5f; g = 0.5f; b = 0.f; }
    else if (peak < 0.9f) { r = 0.7f; g = 0.2f; b = 0.f; }
    else if (peak < 1.f) { r = 1.f; g = 0.f; b = 0.f; }
    else { r = 1.f; g = 0.f; b = 1.f; }
  }
#endif
#ifdef LED_OFF
  r = g = b = 0.f;  // prueba: LED apagado
#endif
  hw.led.Set(r, g, b);
}

// ---------------------------------------------------------------------------
// Loop memory in QSPI flash (2026-11-30)
// Each freeze replaces what is saved: the last 10 s of tape are copied (32
// bit, stereo) and, when the module has been still for a while, written to
// flash. The header is written last: a half copy does not count.
// On power-up the module starts live; B1 held recalls the memory.
// ---------------------------------------------------------------------------
static float DSY_SDRAM_BSS memBuf[2 * kMemFrames];
static const uint32_t kMemBase = 0x100000;   // header; the data goes 4 KB after
static const uint32_t kMemMagic = 0x4c4f4f50u;  // "LOOP"
struct MemHeader {
  uint32_t magic, frames, check, loop;  // loop: length of the hand-recorded loop (0: given by Time)
};
enum MemState { M_IDLE, M_COPY, M_WAIT, M_ERASE, M_WRITE };
static MemState memState = M_IDLE;
static size_t memFrames = 0, memCopied = 0;
static double memSnapHead = 0.0;
static float memLoop = 0.f;
static uint32_t memReadyAt = 0, memBlock = 0, memOffset = 0;

static bool MemQuiet(uint32_t now) {
  return !b1Down && !b2Down && !recording && now - lastButtonEvent > 1000 &&
         (lastTouch == 0 || now - lastTouch > 1000);
}

static void MemSteps(uint32_t now) {
  QSPIHandle& q = hw.seed.qspi;
  if (sWipe) {
    sWipe = false;
    memState = M_IDLE;
    q.EraseSector(kMemBase);  // sin encabezado, no hay memoria
  }
  if (sSnapRequest) {
    sSnapRequest = false;
    memSnapHead = sSnapHead;
    memLoop = sSnapLoop;
    double have = engine.TapeAvailable() - 256.0;
    size_t n = have < static_cast<double>(kMemFrames) ? static_cast<size_t>(have > 0.0 ? have : 0.0)
                                                      : kMemFrames;
    if (n >= 4800) {
      memFrames = n;
      memCopied = 0;
      memState = M_COPY;
    }
  }
  if (sRecall) {
    sRecall = false;
    const float* src = nullptr;
    size_t frames = 0;
    float loop = 0.f;
    if (memState == M_WAIT || memState == M_ERASE || memState == M_WRITE) {
      src = memBuf;  // the copy in RAM is the newest
      frames = memFrames;
      loop = memLoop;
    } else {
      uint8_t* mem = static_cast<uint8_t*>(q.GetData(kMemBase));
      dsy_dma_invalidate_cache_for_buffer(mem, 4096);
      MemHeader h;
      memcpy(&h, mem, sizeof(h));
      if (h.magic == kMemMagic && h.frames >= 4800 && h.frames <= kMemFrames &&
          h.check == (h.frames ^ kMemMagic)) {
        uint8_t* data = static_cast<uint8_t*>(q.GetData(kMemBase + 4096));
        dsy_dma_invalidate_cache_for_buffer(data, h.frames * 8);
        src = reinterpret_cast<const float*>(data);
        frames = h.frames;
        loop = h.loop <= h.frames ? static_cast<float>(h.loop) : 0.f;
      }
    }
    if (src == nullptr) {
      frozen = sFrozen;
      emptyFlashUntil = now + 600;
    } else {
      sMuted = false;
      sMute = true;
      for (uint32_t t = System::GetNow(); !sMuted && System::GetNow() - t < 100;) System::Delay(1);
      engine.Init(hw.SampleRate(), tape_l, tape_r, tapedesigner::kTapeLength);
      engine.LoadFrames(src, frames);
      sLoopSamples = loop;
      frozen = true;
      sFrozen = true;
      param[P_LOOPSPEED] = 0.75f;
      sMute = false;
      recallFlashUntil = now + 400;
    }
    return;
  }

  switch (memState) {
    case M_IDLE:
      break;
    case M_COPY: {
      size_t count = memFrames - memCopied;
      if (count > 8192) count = 8192;
      engine.CopyTape(memBuf + 2 * memCopied, memCopied, count, memFrames, memSnapHead);
      memCopied += count;
      if (memCopied >= memFrames) {
        memState = M_WAIT;
        memReadyAt = now + 2000;
      }
      break;
    }
    case M_WAIT:
      if (now >= memReadyAt && MemQuiet(now)) {
        memBlock = 0;
        memState = M_ERASE;
      }
      break;
    case M_ERASE: {
      if (!MemQuiet(now)) break;
      const uint32_t blocks = (4096 + static_cast<uint32_t>(memFrames) * 8 + 65535) / 65536;
      const uint32_t at = kMemBase + memBlock * 65536;
      q.Erase(at, at + 65536);
      if (++memBlock >= blocks) {
        memOffset = 0;
        memState = M_WRITE;
      }
      break;
    }
    case M_WRITE: {
      if (!MemQuiet(now)) break;
      const uint32_t total = static_cast<uint32_t>(memFrames) * 8;
      uint32_t n = total - memOffset;
      if (n > 4096) n = 4096;
      q.Write(kMemBase + 4096 + memOffset, n,
              reinterpret_cast<uint8_t*>(memBuf) + memOffset);
      memOffset += n;
      if (memOffset >= total) {
        uint8_t page[256];
        memset(page, 0xff, sizeof(page));
        MemHeader h = {kMemMagic, static_cast<uint32_t>(memFrames),
                       static_cast<uint32_t>(memFrames) ^ kMemMagic,
                       static_cast<uint32_t>(memLoop)};
        memcpy(page, &h, sizeof(h));
        q.Write(kMemBase, 256, page);
        memState = M_IDLE;
      }
      break;
    }
  }
  memPhase = memState == M_IDLE ? 0 : (memState == M_ERASE || memState == M_WRITE ? 2 : 1);
}

// ---------------------------------------------------------------------------
// Audio
// ---------------------------------------------------------------------------
void AudioCallback(AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out,
                   size_t size) {
  cpu.OnBlockStart();
  PollButtons(System::GetNow());
  if (sMute) {
    for (size_t i = 0; i < size; i++) out[0][i] = out[1][i] = 0.f;
    sMuted = true;
    return;
  }
  sMuted = false;

  if (sErase) {
    sErase = false;
    engine.Init(hw.SampleRate(), tape_l, tape_r, tapedesigner::kTapeLength);
  }
  tapedesigner::Params p = sParams;
  p.freeze = sFrozen;
  p.stereo = true;  // like M/LR in Max: each channel with its own accident
  p.loop_samples = sFrozen ? sLoopSamples : 0.f;
  engine.SetParams(p);

  while (sClockTicks > 0) {
    sClockTicks = sClockTicks - 1;
    engine.ClockTick();
  }

  // Gate from a keyboard: the held key repeats its place while it stays up.
  static bool wasGate = false;
  const bool gate = sGateHigh;
  if (gate && !wasGate) engine.Hold(0, sGatePlace, 1.f);
  if (!gate && wasGate) engine.Release(0);
  wasGate = gate;

  float tl[64], tr[64];
  if (size > 64) size = 64;
  float peakIn = 0.f;
  for (size_t i = 0; i < size; i++) {
    peakIn = fmaxf(peakIn, fmaxf(fabsf(in[0][i]), fabsf(in[1][i])));
    tl[i] = in[0][i];
    tr[i] = in[1][i];
  }

  engine.Process(tl, tr, out[0], out[1], size);

  float peakOut = 0.f;
  for (size_t i = 0; i < size; i++)
    peakOut = fmaxf(peakOut, fmaxf(fabsf(out[0][i]), fabsf(out[1][i])));
  sMeterIn = peakIn > sMeterIn ? peakIn : sMeterIn * 0.995f;
  sMeterOut = peakOut > sMeterOut ? peakOut : sMeterOut * 0.995f;
  cpu.OnBlockEnd();
}

int main(void) {
#ifndef BLOCK
#define BLOCK 16
#endif
  hw.Init(BLOCK);
  cpu.Init(hw.SampleRate(), BLOCK);
  engine.Init(hw.SampleRate(), tape_l, tape_r, tapedesigner::kTapeLength);
  for (int i = 0; i < 4; i++)
    potFilt[i] = potSmooth[i] = hw.GetPot(static_cast<Pot>(i));
  LoadSettings();
  // At power-on, Feedback takes the value its pot shows, not the saved
  // value: with the pot down there is no feedback. The other parameters
  // keep what was saved and align with the scaling (Tape Sat. on P4 of
  // Delay, for example, darkens the grains if it starts high).
  for (int i = 0; i < 4; i++)
    if (kLayout[layout][i] == P_FEEDBACK)
      param[P_FEEDBACK] = Clamp(potSmooth[i], 0.f, 1.f);
  Anchor();
  BuildParams(&sParams);
  hw.StartAudio(AudioCallback);

  while (1) {
    hw.led.Update();  // the buttons are read in the callback
    uint32_t now = System::GetNow();
    if (cvMode == CVMODE_CLOCK) PollClock();
    else PollGate(now);
    RefreshLayout();
    ReadPots();
    MemSteps(now);
    BuildParams(&sParams);
    UpdateLed(now);
    SaveSettings();
    System::Delay(1);
  }
}
