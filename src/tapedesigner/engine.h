#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "Utility/dsp.h"

/*
 * Tapedesigner's DSP engine, a granular tape delay. The design is in DISENO.md.
 *
 * Portable on purpose: it only depends on DaisySP's dsp.h, so the very same
 * file runs in the firmware and in the desktop simulator (sim/tapedesigner). The
 * engine owns no large memory, the caller hands it the tape buffers: SDRAM on
 * the Daisy, plain static arrays on the desktop.
 *
 * It is a delay. One tape records the input plus the clean echo fed back
 * (Feedback), without pause. The clean echo repeats at the delay time; the
 * fragments chop those same repeats into short read heads, each with its own
 * window, length, speed (pitch, tape style), stereo place and tape accident,
 * all fixed when the fragment is born. Balance blends the two. Only the clean
 * echo feeds back, so the repeats die away like a tape delay's and the loop
 * can never grow by itself.
 *
 * Freeze stops the recording, so nothing on the tape degrades, and only then
 * the fragments overlap without pause and the frozen tape becomes a pad.
 */
namespace tapedesigner {

constexpr float kSampleRate = 48000.f;
constexpr size_t kTapeLength = 30 * 48000;  // 30 s per channel, 11.5 MB
constexpr int kMaxFragments = 32;  // S (stereo) takes two per fragment
// How many can sound at once. The module defines a lower one before including
// this file: with long fragments and Density up, the accidents that lengthen
// them and S pile up more than the overlap says, and the Daisy ran out of time.
#ifndef TAPEDESIGNER_ACTIVE_LIMIT
#define TAPEDESIGNER_ACTIVE_LIMIT kMaxFragments
#endif
constexpr int kActiveLimit = TAPEDESIGNER_ACTIVE_LIMIT;
// How much quieter the far side of a fragment gets at the edge of Spread
// (0.35 = 35 %). The delay between sides is fixed; this level difference is
// what opens the stereo. The module defines a higher one.
#ifndef TAPEDESIGNER_PAN_LEVEL
#define TAPEDESIGNER_PAN_LEVEL 0.35f
#endif
constexpr float kPanLevel = TAPEDESIGNER_PAN_LEVEL;
// Frozen, the slowest a fragment reads (share of normal speed) while it still
// sounds, and the loop speed below which the new ones fade out to silence.
constexpr float kGrainSpeedFloor = 0.05f;
constexpr float kStopFade = 0.15f;
constexpr float kCvFadeSeconds = 0.006f;  // frozen: crossfade of a CV jump
constexpr float kPadOverlap = 3.f;  // frozen: fragments at once, at least
constexpr float kOverlap = 2.f;     // otherwise: back to back, crossfaded
constexpr int kPatternSteps = 16;
constexpr int kNumAlgorithms = 9;
constexpr int kMaxTriggers = 32;  // fragments from the keys, waiting to be born
constexpr int kMaxHeld = 16;
// How far Position reaches back on the tape, frozen or not (JKO, 2026-11-13:
// the whole 30 s made every 1 % a jump of 0.15 s, too coarse to navigate;
// "quisiera probar con solamente 5 segundos y ver"). The tape still keeps
// 30 s, for Time.
constexpr float kPositionSeconds = 5.f;      // keys held down at once, each looping its place

/** Everything in 0..1, the way the Carciofo reads its pots and CVs. */
struct Params {
  // The delay. On the module: layer 1 (and Tape Sat. on layer 2).
  float time = 0.6f;      // first third micro, the rest tape delay
  float feedback = 0.4f;  // how long the repeats last
  float tape_sat = 0.3f;  // body and wear: healthy tape -> worn -> old record
  float wet = 0.6f;       // dry against effect, equal power, 50/50 at 75 %
  float balance = 0.5f;   // echo <-> fragments
  // The fragments.
  float fragments = 0.4f;  // length zone, from micro to phrase
  float intervals = 0.5f;  // intervals the fragments draw, none at noon
  float position = 0.5f;   // where on the tape they read, 0.5 with the echo
  // The knob alone, without the CV. Frozen, the knob drags the loop like a
  // hand on the tape and the CV jumps (2026-11-29). Negative: no CV apart.
  float position_pot = -1.f;
  float spread = 0.5f;     // how much they vary, 0 not at all
  // How many fragments are born by themselves, with the grid: 0 none, so
  // only the keys (Trigger, Hold) make them; in between, by chance; 0.75
  // all of them, back to back (how it always was). Since 2026-11-29 (JKO),
  // from 0.75 up the fragments overlap each other more, from two at once to
  // six at the end: a thick cloud, most of all for medium and long
  // fragments, which used to overlap least.
  float density = 0.75f;
  float pitch = 0.f;  // every fragment, in semitones (the module's; Max: 0)
  bool freeze = false;
  // The accidents: which (the pad, or the module's character pot) and how
  // many (accidents, 0 clean).
  float accidents = 0.f;
  float character = 0.f;  // the module: one character at a time, in zones
  // The pad: the characters blend by how close (pad_x, pad_y) is to each
  // one's point (kPadPoints), instead of the character pot's zones.
  bool pad = false;
  float pad_x = 0.5f, pad_y = 0.5f;
  // M / LR: false, both channels share each accident; true, each has its own:
  // the same fragment, worn differently on each track of the tape.
  bool stereo = false;
  // The frozen loop plays backwards (the module: Position in its first fifth).
  // Only the frozen echo; the fragments keep their own direction.
  bool reverse = false;
  // The module (2026-11-29). Shape of every fragment's window: 0 pulse, 1/3
  // ramp, 2/3 triangle (the bell the caller asks for), 1 saw. Negative: how it
  // always was, percussive for the short ones (Max, the simulator).
  float grain_shape = -1.f;
  // Filter on the output of the effect, the dry input stays as it is: 0.5
  // neutral, below it a low-pass, above it a high-pass.
  float filter = 0.5f;
  // Speed of the frozen loop, -2..2: 0 stops it, negative plays it backwards.
  float loop_speed = 1.f;
  // Only the keys (Hold, Trigger) make fragments: nothing is born by itself and
  // the clock is not read. The module's gate modes (2026-11-29).
  bool keys_only = false;
  /** Frozen: the loop is this many samples long, whatever Time says (a loop
      recorded by hand, B1 double click). 0 leaves it to Time. */
  float loop_samples = 0.f;
  // The envelope of the held keys on the fragments (the module's pitch mode,
  // for pads), a morph (2026-12-01, JKO): at 0 percussive with a long tail (5 ms
  // attack, 2 s release), at 0.5 almost square (10 ms and 15 ms), at 1 a long
  // attack and a short tail (1.5 s and 30 ms). The key sustains while it is
  // held. Negative: no envelope, the fragments sound as they are born.
  float note_env = -1.f;
  // Where a key's place (0..1) lands: 0, on the stretch that repeats (the
  // delay time, or the frozen loop). Over 0, on the last this many seconds of
  // tape, whatever Time is (the module's place mode: the whole keyboard walks
  // the last 5 s). Position still moves the set.
  float place_seconds = 0.f;
};

// Accidents a fragment can suffer.
enum Accident : uint8_t {
  kNone = 0,
  kReverse,
  kDrift,
  kSpeed,
  kDropout,
  kJump,
  kRepeat,
  kLength,
  kWow,  // the pitch undulates: slow wow, a fine flutter on top, a faint hiss
  kDip,  // a soft drop in level, worn tape losing contact for a moment
  kCut,  // an abrupt gap in the middle: creased tape, oxide gone
  kNumAccidents
};

struct Algorithm {
  const char* name;
  float density;                  // share of steps with an accident
  float weight[kNumAccidents];    // how likely each accident is
};

// The characters, ordered from clean to destroyed (the zones of Error).
// Weights: -, rev, drift, speed, drop, jump, repeat, length, wow, dip, cut. On
// their own they are subtle; Accidents brings the chaos. Until 2026-11-06 they were
// Limpio, Gastada, Tartamudo, Tijera, Motor, Deriva, Espejo and Destruida.
constexpr Algorithm kAlgorithms[kNumAlgorithms] = {
    {"Clean", 0.f, {0, 0, 0, 0, 0, 0, 0, 0}},
    {"Magnetic", 0.50f, {0, 0, 0, 0, 0, 0, 0, 0, 0.8f, 0.2f}},
    {"Falted", 0.18f, {0, 0, 0, 0, 0, 0, 1.f, 0.25f}},
    {"Cutted", 0.15f, {0, 0, 0, 0, 0, 0.8f, 0, 0.3f}},
    {"Mechanic", 0.15f, {0, 0, 0, 1.f, 0, 0, 0, 0}},
    {"Elastic", 0.12f, {0, 0, 1.f, 0, 0, 0, 0, 0}},
    {"Twisted", 0.30f, {0, 1.f, 0, 0, 0, 0.25f, 0, 0}},
    // A destroyed tape, not a crazy granular: no reverse, no x2 or repeats.
    // Abrupt gaps first, then jumps, a deep wow and soft dips.
    {"Degraded", 0.45f, {0, 0, 0, 0, 0, 1.f, 0, 0, 0.8f, 0.4f, 1.5f}},
    // DIGITAL (2026-11-13), a DAT or a CD rather than tape: the blend's share
    // of it crushes the repeats (fewer bits, a lower sample rate, see Lofi),
    // and its accidents are digital: skips (a repeat), stutters (the length,
    // on the echo), mutes.
    {"Digital", 0.25f, {0, 0, 0, 0, 0.6f, 0, 0.8f, 0.6f}},
};
constexpr int kClean = 0;
constexpr int kDegraded = 7;
constexpr int kDigital = 8;

/** Where each character sits on the pad, 0..1 from the top left:
    six round the edges and two in the middle, Clean above and Degraded
    below. The pad is kPadAspect times taller than wide. */
struct PadPoint {
  float x, y;
};
constexpr PadPoint kPadPoints[kNumAlgorithms] = {
    {0.5f, 0.27f},   // Clean: not on the pad since 2026-11-13
    {0.18f, 0.1f},   // Magnetic
    {0.82f, 0.5f},   // Falted
    {0.82f, 0.9f},   // Cutted
    {0.18f, 0.5f},   // Mechanic
    {0.18f, 0.9f},   // Elastic
    {0.82f, 0.1f},   // Twisted
    {0.5f, 0.73f},   // Degraded
    {0.5f, 0.27f},   // Digital, on the middle axis, above Degraded
};
constexpr float kPadAspect = 1.4f;

/** How much of each character a point of the pad holds, adding up to 1. Like
    a Kaoss Pad: the closer, the more; right on a point it is that character
    alone, and halfway between two it is half and half. */
inline void PadMix(float x, float y, float* mix) {
  // Clean is not on the pad (2026-11-13): Accidents at 0 is clean.
  float total = 0.f;
  mix[kClean] = 0.f;
  for (int i = 1; i < kNumAlgorithms; i++) {
    const float dx = x - kPadPoints[i].x;
    const float dy = (y - kPadPoints[i].y) * kPadAspect;
    const float d2 = dx * dx + dy * dy;
    mix[i] = 1.f / (d2 * d2 + 1e-5f);
    total += mix[i];
  }
  for (int i = 1; i < kNumAlgorithms; i++) mix[i] /= total;
}

constexpr float kDriftSemitones = 5.f;  // how far a drift can go, either way

// Clock ratios for the tape part of Time, the same as Eco: /8 to x8.
constexpr int kNumRatios = 11;
constexpr float kRatios[kNumRatios] = {1.f / 8, 1.f / 4, 1.f / 3, 1.f / 2,
                                       2.f / 3, 1.f,     2.f,     3.f,
                                       4.f,     5.f,     8.f};
constexpr const char* kRatioNames[kNumRatios] = {
    "/8", "/4", "/3", "/2", "/1.5", "x1", "x2", "x3", "x4", "x5", "x8"};

constexpr float kMicroSplit = 1.f / 3.f;  // Time: micro below, tape above

/** Small and fast random numbers, the same on every platform. */
class Random {
 public:
  void Seed(uint32_t seed) { state_ = seed ? seed : 0x9e3779b9u; }
  uint32_t Next() {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return state_;
  }
  /** 0 <= x < 1 */
  float Uniform() { return (Next() >> 8) * (1.f / 16777216.f); }
  /** -1 <= x < 1 */
  float Bipolar() { return Uniform() * 2.f - 1.f; }

 private:
  uint32_t state_ = 0x9e3779b9u;
};

/** The tape: a stereo ring buffer addressed by absolute sample positions, so
    a read head keeps its place on the tape while the recording moves on. */
/** sin(pi/2 x)^2 for x in 0..1 from a table: the fade of every fragment, every
    sample, was a sinf each, which is a lot with ten fragments. */
struct FadeTable {
  float v[258];
  FadeTable() {
    for (int i = 0; i < 258; i++) {
      const float s = sinf(1.57079632f * static_cast<float>(i) / 256.f);
      v[i] = s * s;
    }
  }
};
static const FadeTable kFadeTable;
inline float FadeShape(float x) {
  const float t = x * 256.f;
  const int i = static_cast<int>(t);
  return kFadeTable.v[i] + (kFadeTable.v[i + 1] - kFadeTable.v[i]) * (t - static_cast<float>(i));
}

class Tape {
 public:
  void Init(float* left, float* right, size_t length) {
    buffer_[0] = left;
    buffer_[1] = right;
    length_ = length;
    for (size_t i = 0; i < length_; i++) left[i] = right[i] = 0.f;
    written_ = 0;
    write_index_ = 0;
    head_d_ = oldest_d_ = 0.0;
  }

  void Write(float left, float right) {
    buffer_[0][write_index_] = left;
    buffer_[1][write_index_] = right;
    if (++write_index_ >= length_) write_index_ = 0;
    written_++;
    head_d_ += 1.0;
    if (written_ > length_) oldest_d_ = head_d_ - static_cast<double>(length_) + 4.0;
  }

  /** Samples recorded so far, the position of the record head. */
  double head() const { return head_d_; }

  /** The sample written `back` samples ago, no interpolation (1 is the newest).
      Saves the tape to the flash. */
  float Raw(int channel, size_t back) const {
    if (back < 1) back = 1;
    if (back > length_) back = length_;
    const size_t i = write_index_ >= back ? write_index_ - back
                                          : write_index_ + length_ - back;
    return buffer_[channel][i];
  }

  /** The oldest position that can still be read. */
  double oldest() const { return oldest_d_; }

  /** Recorded material available, in samples. */
  double available() const { return head() - oldest(); }

  float Read(int channel, double position) const {
    // Counted back from the record head, in doubles kept up to date by Write:
    // the 64-bit integer conversions and modulos this used to do cost too
    // much on the Daisy with many fragments (two reads per fragment per
    // sample). d is how far behind the head, between 2 and the oldest tape.
    double d = head_d_ - position;
    double farthest = head_d_ - oldest_d_;
    const double limit = static_cast<double>(length_) - 0.001;  // back <= length_
    if (farthest > limit) farthest = limit;
    if (!(d >= 2.0)) d = 2.0;  // also takes NaN
    if (d > farthest) d = farthest;
    if (d < 0.0) d = 0.0;      // an empty tape
    const uint32_t n = static_cast<uint32_t>(d);
    const float frac = 1.f - static_cast<float>(d - static_cast<double>(n));
    size_t back = static_cast<size_t>(n) + 1;  // the sample before position
    if (back > length_) back = length_;
    const size_t i0 = write_index_ >= back ? write_index_ - back
                                           : write_index_ + length_ - back;
    const size_t i1 = i0 + 1 >= length_ ? 0 : i0 + 1;  // one sample later
    const float* buffer = buffer_[channel];
    const float x0 = buffer[i0];
    const float x1 = buffer[i1];
    return x0 + (x1 - x0) * frac;
  }

 private:
  float* buffer_[2] = {nullptr, nullptr};
  size_t length_ = 1;
  size_t write_index_ = 0;  // written_ % length_, without the division
  uint64_t written_ = 0;
  double head_d_ = 0.0;    // written_ and the oldest readable position,
  double oldest_d_ = 0.0;  // as doubles, so Read does no integer conversions
};

/** Delay time in samples. The first third of the pot is micro (1 to 50 ms,
    always free), the rest is tape delay: 50 ms to 2.5 s free, or a ratio of
    the clock period when a clock runs. Until 2026-11-13 the last 15 % was a
    loop zone up to 10 s; JKO found it too long ("es un delay muy largo"),
    and frozen it made a loop longer than Position's reach. Long loops are
    the cassette's (Loop) now. */
inline float TimeSamples(float time, float sample_rate, float clock_period,
                         int* ratio_index) {
  *ratio_index = -1;
  if (time < kMicroSplit) {
    const float u = time / kMicroSplit;
    return 0.001f * powf(50.f, u) * sample_rate;
  }
  const float u = (time - kMicroSplit) / (1.f - kMicroSplit);
  if (clock_period > 0.f) {
    int i = static_cast<int>(u * (kNumRatios - 1) + 0.5f);
    if (i < 0) i = 0;
    if (i > kNumRatios - 1) i = kNumRatios - 1;
    *ratio_index = i;
    return clock_period * kRatios[i];
  }
  // Free: 50 ms to 2.5 s.
  return 0.05f * powf(50.f, u) * sample_rate;
}

/** Centre of the fragment length zone, in seconds. */
inline float FragmentSeconds(float fragments, bool frozen = false) {
  // Frozen, the shortest fragments are 10 ms (it was 40 ms until
  // 2026-11-06): at the bottom they bubble like running water rather than
  // blend into a cloud, and that is now in reach on purpose.
  // 2026-11-29 (JKO): the fragments only felt like fragments from 75 % and
  // the long ones had a quarter of the knob. Two stretches now: 10 ms to
  // 500 ms in the first half, 500 ms to 2 s in the second.
  if (frozen) {
    if (fragments < 0.5f) return 0.01f * powf(50.f, 2.f * fragments);
    return 0.5f * powf(4.f, 2.f * (fragments - 0.5f));
  }
  return 0.005f * powf(400.f, fragments);             // 5 ms to 2 s
}

/** Spread of the zone around its centre, in octaves either way. Frozen and
    short, the lengths vary less, so the cloud stays even. */
inline float FragmentSpread(float fragments, bool frozen = false) {
  if (frozen) return 0.15f + 0.7f * fragments;
  return 0.35f + 0.5f * fragments;
}

/** With a clock, Fragments steps through note values instead of
    milliseconds, so the fragments make rhythms; without one it is free and
    textural. In beats (one clock pulse is a quarter note). */
constexpr int kNumDivisions = 12;
// 2026-11-29 (JKO): two steps of texture, then rhythm with triplets, up to
// two bars. In beats; 1/16T is a sixteenth triplet.
constexpr float kDivisions[kNumDivisions] = {
    1.f / 32, 1.f / 16, 1.f / 8, 1.f / 6, 1.f / 4, 1.f / 3,
    1.f / 2,  2.f / 3,  1.f,     2.f,     4.f,     8.f};
constexpr const char* kDivisionNames[kNumDivisions] = {
    "1/128", "1/64", "1/32", "1/16T", "1/16", "1/8T",
    "1/8",   "1/4T", "1/4",  "1/2",   "1",    "2"};

inline int FragmentDivision(float fragments) {
  int i = static_cast<int>(fragments * (kNumDivisions - 1) + 0.5f);
  return i < 0 ? 0 : (i > kNumDivisions - 1 ? kNumDivisions - 1 : i);
}

/** The tape character on the repeats. Tape 0..1 goes from a healthy tape
    to a worn cassette to an old record:
      0-40 %   healthy tape: lowpass from 16 to 6 kHz
      40-75 %  worn cassette: lowpass to 2.5 kHz, highpass up to 150 Hz,
               sample rate 48 down to 12 kHz, 12 down to 8 bits
      75-100 % old record: band of about 350 Hz to 2.8 kHz, 8 kHz, 6 bits,
               crackles and pops
    Hiss rises from 30 %. Hiss and crackles follow the repeats: they sound
    while there are repeats and die away with them. */
class Lofi {
 public:
  void Init(float sample_rate, uint32_t seed) {
    sample_rate_ = sample_rate;
    random_.Seed(seed);
    Set(0.f, 0.f, 0.f);
  }

  /** Once per block. tape: the filters, the body of the tape (Tape). noise:
      hiss and crackles (Degraded's share, since 2026-11-13; it was Tape's).
      crush: fewer bits and a lower sample rate (Digital's share; it was
      Tape's from 40 %). */
  void Set(float tape, float noise, float crush) {
    auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
    auto ramp = [](float x, float lo, float hi) {
      return x <= lo ? 0.f : (x >= hi ? 1.f : (x - lo) / (hi - lo));
    };
    const float healthy = ramp(tape, 0.f, 0.4f);
    const float worn = ramp(tape, 0.4f, 0.75f);
    const float record = ramp(tape, 0.75f, 1.f);

    float lp = 16000.f * powf(6000.f / 16000.f, healthy);
    lp *= powf(2500.f / 6000.f, worn);
    lp = lerp(lp, 2800.f, record);
    float hp = worn > 0.f ? lerp(20.f, 150.f, worn) : 0.f;
    hp = lerp(hp, 350.f, record);
    lp_coeff_ = 1.f - expf(-TWOPI_F * lp / sample_rate_);
    hp_coeff_ = hp > 0.f ? 1.f - expf(-TWOPI_F * hp / sample_rate_) : 0.f;

    // Digital: 48 kHz and 16 bits down to 6 kHz and 6 bits.
    const float rate = crush > 0.f ? 48000.f * powf(6000.f / 48000.f, crush)
                                   : sample_rate_;
    hold_increment_ = rate >= sample_rate_ ? 0.f : rate / sample_rate_;
    const float bits = crush > 0.f ? lerp(16.f, 6.f, crush) : 0.f;
    steps_ = bits > 0.f ? exp2f(bits - 1.f) : 0.f;

    hiss_ = 0.004f * noise * noise;
    crackle_rate_ = 12.f * noise / sample_rate_;  // up to 12 per second
  }

  /** envelope: how much repeat is sounding, 0..1, gates hiss and crackles.
      noise false on the feedback path, so noise never builds up there. */
  void Process(float* l, float* r, float envelope, bool noise) {
    float x[2] = {*l, *r};

    // Sample rate reduction: hold a sample until the slower clock ticks.
    if (hold_increment_ > 0.f) {
      hold_phase_ += hold_increment_;
      if (hold_phase_ >= 1.f) {
        hold_phase_ -= 1.f;
        held_[0] = x[0];
        held_[1] = x[1];
      }
      x[0] = held_[0];
      x[1] = held_[1];
    }
    // Fewer bits.
    if (steps_ > 0.f) {
      for (auto& v : x) v = roundf(v * steps_) / steps_;
    }
    // Hiss and crackles, through the same narrow band as the music.
    if (noise) {
      const float gate = fminf(1.f, envelope * 8.f);
      if (hiss_ > 0.f) {
        x[0] += hiss_ * gate * random_.Bipolar();
        x[1] += hiss_ * gate * random_.Bipolar();
      }
      if (crackle_rate_ > 0.f && random_.Uniform() < crackle_rate_) {
        const float u = random_.Uniform();
        crackle_ = (0.03f + 0.25f * u * u * u) * gate *
                   (random_.Uniform() < 0.5f ? -1.f : 1.f);
      }
      x[0] += crackle_;
      x[1] += crackle_ * 0.8f;
      crackle_ *= 0.82f;  // a click of a fraction of a millisecond
    }
    for (int c = 0; c < 2; c++) {
      if (hp_coeff_ > 0.f) {
        highpass_[c] += hp_coeff_ * (x[c] - highpass_[c]);
        x[c] -= highpass_[c];
      }
      lowpass_[c][0] += lp_coeff_ * (x[c] - lowpass_[c][0]);
      lowpass_[c][1] += lp_coeff_ * (lowpass_[c][0] - lowpass_[c][1]);
      x[c] = lowpass_[c][1];
    }
    *l = x[0];
    *r = x[1];
  }

 private:
  float sample_rate_ = kSampleRate;
  Random random_;
  float lp_coeff_ = 1.f, hp_coeff_ = 0.f;
  float hold_increment_ = 0.f, hold_phase_ = 0.f;
  float held_[2] = {0.f, 0.f};
  float steps_ = 0.f;
  float hiss_ = 0.f, crackle_rate_ = 0.f, crackle_ = 0.f;
  float highpass_[2] = {0.f, 0.f};
  float lowpass_[2][2] = {{0.f, 0.f}, {0.f, 0.f}};
};

class Engine {
 public:
  void Init(float sample_rate, float* tape_l, float* tape_r,
            size_t tape_length) {
    sample_rate_ = sample_rate;
    tape_.Init(tape_l, tape_r, tape_length);
    random_.Seed(0x43686f63u);  // "Choc"

    delay_ = 0.3f * sample_rate_;
    for (auto& f : fragment_) f.active = false;
    stream_next_ = 0.f;
    pending_ = 0;
    holding_ = 0;

    wobble_phase_ = flutter_phase_ = 0.f;
    feedback_[0] = feedback_[1] = 0.f;
    dc_[0] = dc_[1] = 0.f;
    lofi_out_.Init(sample_rate_, 0x6c6f6669u);
    lofi_feedback_.Init(sample_rate_, 0x74617065u);
    wet_envelope_ = 0.f;
    hit_ = body_ = 0.f;

    env_fast_ = env_slow_ = 0.f;
    refractory_ = 0;

    clock_period_ = 0.f;
    since_clock_ = 0;
    clock_count_ = 0;
    clock_pending_ = false;
    grid_phase_ = 0.f;

    frozen_ = false;
    algorithm_ = 0;
    for (int i = 0; i < kNumAlgorithms; i++) {
      mix_[i] = pattern_mix_[i] = i == kClean ? 1.f : 0.f;
    }
    Blend();
    step_ = 0;
    GeneratePattern(0.f);
  }

  void SetParams(const Params& params) {
    params_ = params;
    if (params_.pad) {
      // The pad blends the characters, like a Kaoss Pad.
      PadMix(params_.pad_x, params_.pad_y, mix_);
      int a = 0;
      for (int i = 1; i < kNumAlgorithms; i++) {
        if (mix_[i] > mix_[a]) a = i;
      }
      algorithm_ = a;
    } else {
      // The character pot (the module) picks one character in fixed zones, with a little
      // hysteresis so a CV or a shaky pot does not flicker between two.
      const float zone = params_.character * kNumAlgorithms;
      if (fabsf(zone - (algorithm_ + 0.5f)) > 0.58f) {
        int a = static_cast<int>(zone);
        if (a < 0) a = 0;
        if (a > kNumAlgorithms - 1) a = kNumAlgorithms - 1;
        algorithm_ = a;
      }
      for (int i = 0; i < kNumAlgorithms; i++) {
        mix_[i] = i == algorithm_ ? 1.f : 0.f;
      }
    }
    Blend();
    // A new pattern once the blend has moved far enough from the one the
    // pattern was made with: right away when the pot changes zone, every
    // little while when the pad is dragged. Otherwise the loop just mutates.
    float moved = 0.f;
    for (int i = 0; i < kNumAlgorithms; i++) {
      moved += fabsf(mix_[i] - pattern_mix_[i]);
    }
    if (moved > 0.3f) {
      for (int i = 0; i < kNumAlgorithms; i++) pattern_mix_[i] = mix_[i];
      GeneratePattern(params_.accidents);
    }
  }

  /** A rising edge at CV1. */
  void ClockTick() { clock_pending_ = true; }

  /** A key, like the seed of Beads or the trigger of Clouds: fragments are
      born at a place on the stretch that repeats (0 its start, 1 its end),
      as loud as velocity (0..1). Spread at its minimum is one fragment right
      there; higher, a few more, scattered around the place and in time, a
      small cloud per key. Call between Process calls. */
  void Trigger(float place, float velocity, float share = 1.f) {
    if (velocity <= 0.f) return;
    const float spread = params_.spread;
    const int count = 1 + static_cast<int>(spread * 6.f + 0.5f);
    const float length = TriggerLength();
    // Louder for a harder hit, a little more than in proportion; a cloud
    // shares the level between its fragments.
    const float level =
        velocity * sqrtf(velocity) * share / sqrtf(static_cast<float>(count));
    for (int k = 0; k < count && pending_ < kMaxTriggers; k++) {
      Pending& p = waiting_[pending_++];
      const float scatter = k == 0 ? 0.f : spread * 0.08f * random_.Bipolar();
      float at = place + scatter;
      at = at < 0.f ? 0.f : (at > 1.f ? 1.f : at);
      p.at = Place(at);
      p.wait = k == 0 ? 0.f : spread * length * random_.Uniform();
      p.level = level;
      // With a clock the cloud keeps the note value; free, Spread varies it.
      p.length = clock_period_ > 0.f
                     ? length
                     : length * exp2f(FragmentSpread(params_.fragments, frozen_) *
                                      2.f * spread * random_.Bipolar());
    }
  }

  /** A key with a gate: pressed (velocity above 0), it triggers like
      Trigger and, while it stays down, triggers again from the same place
      every fragment length (the note value with a clock), so the place loops
      until the key is released (velocity 0), like a sampler with its gate.
      A short note is a single shot, as before: the fragment playing when the
      key comes up always ends its window, never cut. key tells the keys
      apart (the MIDI note). Call between Process calls. */
  void Hold(int key, float place, float velocity) {
    for (int i = 0; i < holding_; i++) {  // the same key again starts over
      if (held_[i].key == key) held_[i--] = held_[--holding_];
    }
    if (velocity <= 0.f) return;
    Trigger(place, velocity);
    if (holding_ >= kMaxHeld) return;
    Held& h = held_[holding_++];
    h.key = key;
    h.place = place;
    h.velocity = velocity;
    h.next = TriggerLength();
    h.down = true;
  }

  void Release(int key) {
    for (int i = 0; i < holding_; i++) {
      if (held_[i].key != key) continue;
      // With the note envelope the key keeps being born until its release
      // has faded out; otherwise nothing would be left to fade.
      if (params_.note_env >= 0.f && note_level_ > 0.001f) {
        held_[i].down = false;
      } else {
        held_[i--] = held_[--holding_];
      }
    }
  }


  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t size) {
    UpdateFreeze();

    int ratio_index;
    const float target_delay =
        TimeSamples(params_.time, sample_rate_, clock_period_, &ratio_index);
    ratio_index_ = ratio_index;
    const float max_delay = static_cast<float>(tape_.available()) - 64.f;
    float delay_target = target_delay;
    if (delay_target > max_delay && max_delay > 48.f) delay_target = max_delay;
    target_delay_ = delay_target;

    // Just under 1 at the top: at 100 % it fades very slowly instead of
    // building up (infinite is Freeze's).
    const float feedback = 0.98f * params_.feedback;
    const float tape = params_.tape_sat;
    const float drive = 1.f + 2.5f * tape;
    // The pad is a general layer: Degraded brings the noise, Digital the
    // crush, more with Accidents.
    const float more = params_.accidents;  // 0: none
    const float noise = fminf(1.f, mix_[kDegraded] * more);
    const float crush = fminf(1.f, mix_[kDigital] * more);
    lofi_out_.Set(tape, noise, crush);
    lofi_feedback_.Set(tape, 0.f, crush);
    const float dc = 1.f - expf(-TWOPI_F * 20.f / sample_rate_);
    const float ms = 0.001f * sample_rate_;
    // 2026-11-30 (JKO): with Tape Sat. at 0 the delay is steady, no wobble (it was
    // 0.2 ms, which sweeps the comb against a correlated input like a wah).
    const float wobble_depth = 1.8f * tape * ms;  // 0 to 1.8 ms
    const float flutter_depth = 0.12f * tape * ms;
    // The old record: a slower, deeper wow on top, up to 2.5 ms.
    const float wow_depth = fmaxf(0.f, (tape - 0.75f) * 4.f) * 2.5f * ms;
    const float wobble_inc = 0.8f / sample_rate_;
    const float flutter_inc = 6.3f / sample_rate_;
    const float wow_inc = 0.33f / sample_rate_;
    const float envelope_release = expf(-1.f / (0.3f * sample_rate_));
    // Tape's saturation on the repeats: the hits are pushed into it, so they
    // break up at the attack and the tail stays clean. Low Tape, almost clean.
    const float sat_drive = 1.f + 3.f * tape;
    const float sat_punch = 1.5f * tape;
    const float hit_attack = 1.f - expf(-1.f / (0.0005f * sample_rate_));
    const float hit_release = 1.f - expf(-1.f / (0.03f * sample_rate_));
    const float body_attack = 1.f - expf(-1.f / (0.02f * sample_rate_));
    const float body_release = 1.f - expf(-1.f / (0.15f * sample_rate_));

    // Mix: equal power, 50/50 at 75 % of the travel.
    const float m = params_.wet;
    const float x = m < 0.75f ? m / 0.75f * 0.5f : 0.5f + (m - 0.75f) * 2.f;
    const float dry_gain = cosf(x * kHalfPi);
    const float wet_gain = sinf(x * kHalfPi);
    // Balance is a linear blend: the echo and the fragments are the same
    // material, an equal power blend would make them louder in the middle.
    const float grain_gain = params_.balance;
    const float echo_gain = 1.f - grain_gain;

    UpdateOutputFilter();
    // Limiter at the end of the effect (2026-11-30, JKO): the micro glitches of
    // cutting percussion sometimes sound too loud. A peak limiter with a very
    // fast attack (about 0.15 ms) and a slow release (80 ms), which only
    // touches what goes over about -6 dBFS, and +2 dB of make-up gain.
    const float lim_attack = 1.f - expf(-1.f / (0.00015f * sample_rate_));
    const float lim_release = 1.f - expf(-1.f / (0.08f * sample_rate_));
    constexpr float kLimitThreshold = 0.5f;
    constexpr float kLimitMakeup = 1.26f;
    // The note envelope's times, in seconds, once per block: percussive with a
    // long tail on the left, almost square at the centre, a long attack and a
    // short tail on the right (each stretch moves in a straight line in log).
    float attack = 0.01f, release = 0.015f;
    if (params_.note_env >= 0.f) {
      const float env = params_.note_env;
      if (env < 0.5f) {
        const float t = 2.f * env;
        attack = 0.005f * powf(2.f, t);
        release = 2.f * powf(0.0075f, t);
      } else {
        const float t = 2.f * (env - 0.5f);
        attack = 0.01f * powf(150.f, t);
        release = 0.015f * powf(2.f, t);
      }
    }
    for (size_t i = 0; i < size; i++) {
      // Clock, measured here so it is sample accurate.
      since_clock_++;
      if (clock_pending_) {
        clock_pending_ = false;
        OnClock();
      }
      if (clock_period_ > 0.f &&
          since_clock_ > static_cast<uint32_t>(clock_period_ * 2.5f) + 4800) {
        clock_period_ = 0.f;  // the clock stopped, Time is free again
        clock_run_ = 0;
        last_interval_ = 0.f;
      }

      // Tape speed wanders: slow wobble plus a faint flutter.
      wobble_phase_ += wobble_inc;
      if (wobble_phase_ >= 1.f) wobble_phase_ -= 1.f;
      flutter_phase_ += flutter_inc;
      if (flutter_phase_ >= 1.f) flutter_phase_ -= 1.f;
      wow_phase_ += wow_inc;
      if (wow_phase_ >= 1.f) wow_phase_ -= 1.f;
      const float wobble =
          wobble_depth * 0.5f * (1.f + sinf(TWOPI_F * wobble_phase_)) +
          flutter_depth * 0.5f * (1.f + sinf(TWOPI_F * flutter_phase_)) +
          wow_depth * 0.5f * (1.f + sinf(TWOPI_F * wow_phase_));

      // A change of Time glides like a tape speed change.
      daisysp::fonepole(delay_, target_delay_, 0.0006f);

      if (!frozen_) DetectAttack(in_l[i], in_r[i]);
      AdvanceGrid();

      // Clean echo.
      float echo[2];
      if (frozen_) {
        ReadLoop(wobble, echo);
      } else {
        const double at = tape_.head() - delay_ - wobble;
        echo[0] = tape_.Read(0, at);
        echo[1] = tape_.Read(1, at);
      }
      // The pad on the echo too: each repetition can have an accident, like
      // a fragment. With Feedback it is recorded again, so it builds up.
      WearEcho(wobble, echo);

      // Fragments.
      ProcessBirths();
      float grains[2] = {0.f, 0.f};
      // The tape's wobble moves where each fragment starts reading: at Spread
      // 0 the fragments leave it out, so every repeat reads exactly the same.
      ProcessFragments(wobble * SpreadPlace(), grains);
      if (params_.note_env >= 0.f) {
        // Attack while a key is held, release when none is.
        bool key_down = false;
        for (int k = 0; k < holding_; k++) key_down = key_down || held_[k].down;
        if (key_down) {
          note_level_ += 1.f / (attack * sample_rate_);
          if (note_level_ > 1.f) note_level_ = 1.f;
        } else {
          note_level_ -= 1.f / (release * sample_rate_);
          if (note_level_ < 0.f) note_level_ = 0.f;
        }
        grains[0] *= note_level_;
        grains[1] *= note_level_;
      }

      float wet[2] = {echo_gain * echo[0] + grain_gain * grains[0],
                      echo_gain * echo[1] + grain_gain * grains[1]};
      // The filter on the output of the effect (the dry input is not touched).
      for (int c = 0; c < 2; c++) {
        float y = wet[c];
        // Two stages each (24 dB per octave): the first one resonates, the
        // second is a plain Butterworth.
        y = OutputSvf(1, c, OutputSvf(0, c, y));  // low-pass
        wet[c] = OutputSvf(3, c, OutputSvf(2, c, y));  // high-pass
      }
      // A transient is the fast envelope well above the slow one; it pushes
      // the sound into the saturator, up to +10 dB, and it breaks up.
      const float level = fmaxf(fabsf(wet[0]), fabsf(wet[1]));
      hit_ += (level - hit_) * (level > hit_ ? hit_attack : hit_release);
      body_ += (level - body_) * (level > body_ ? body_attack : body_release);
      const float transient = fminf(2.f, fmaxf(0.f, hit_ - body_) / (body_ + 0.01f));
      const float push = sat_drive * (1.f + sat_punch * transient);
      for (int c = 0; c < 2; c++) {
        wet[c] = daisysp::SoftClip(wet[c] * push) / sat_drive;
      }
      // The tape character, on the repeats only. Hiss and crackles follow
      // how much repeat is sounding.
      wet_envelope_ = fmaxf(fmaxf(fabsf(wet[0]), fabsf(wet[1])),
                            wet_envelope_ * envelope_release);
      lofi_out_.Process(&wet[0], &wet[1], wet_envelope_, true);
      {
        const float peak = fmaxf(fabsf(wet[0]), fabsf(wet[1]));
        const float target = peak > kLimitThreshold ? kLimitThreshold / peak : 1.f;
        lim_gain_ += (target - lim_gain_) * (target < lim_gain_ ? lim_attack : lim_release);
        const float g = lim_gain_ * kLimitMakeup;
        wet[0] *= g;
        wet[1] *= g;
      }

      // Feedback through the tape: only the clean echo, darker and saturated
      // on every pass. Frozen, nothing is written, so nothing degrades.
      if (!frozen_) {
        for (int c = 0; c < 2; c++) {
          feedback_[c] = echo[c];
        }
        // Each pass goes through the tape again: a copy of a copy.
        lofi_feedback_.Process(&feedback_[0], &feedback_[1], 0.f, false);
        // A 20 Hz high-pass, always: the DC and rumble of an input never
        // build up in the loop.
        for (int c = 0; c < 2; c++) {
          dc_[c] += dc * (feedback_[c] - dc_[c]);
          feedback_[c] -= dc_[c];
        }
        for (int c = 0; c < 2; c++) {
          feedback_[c] = daisysp::SoftClip(feedback_[c] * drive) / drive;
        }
        tape_.Write(daisysp::SoftClip(in_l[i] + feedback * feedback_[0]),
                    daisysp::SoftClip(in_r[i] + feedback * feedback_[1]));
      }

      out_l[i] = daisysp::SoftClip(dry_gain * in_l[i] + wet_gain * wet[0]);
      out_r[i] = daisysp::SoftClip(dry_gain * in_r[i] + wet_gain * wet[1]);
    }
  }

  // State for the LED and the simulator's display.
  bool frozen() const { return frozen_; }
  /** How much of each character is in the blend, adding up to 1. */
  float character_mix(int i) const { return mix_[i]; }
  bool clocked() const { return clock_period_ > 0.f; }
  float delay_seconds() const { return target_delay_ / sample_rate_; }
  int ratio_index() const { return ratio_index_; }
  /** The character that weighs the most in the blend. */
  int algorithm() const { return algorithm_; }
  int active_fragments() const {
    int n = 0;
    for (const auto& f : fragment_) n += f.active;
    return n;
  }
  /** Count of grid beats and attacks, a change means a new one happened. */
  uint32_t grid_beats() const { return grid_beats_; }
  uint32_t attacks() const { return attacks_; }

  /** What a screen needs to draw the tape as a looper: the stretch that
      repeats, where it is being played, and where each fragment reads.
      Positions are absolute on the tape, as Tape uses them. */
  struct View {
    bool frozen;
    double head;    // the record head
    double start;   // the stretch that repeats starts here...
    float length;   // ...and is this many samples long
    float cursor;   // where it is being played, 0..1 of the stretch
    int grains;
    double grain_at[kMaxFragments];
    float grain_level[kMaxFragments];  // the fragment's window right now
  };
  void GetView(View* v) const {
    v->frozen = frozen_;
    v->head = tape_.head();
    if (frozen_) {
      v->length = loop_length_;
      v->start = loop_start_;
      v->cursor = loop_phase_ / loop_length_;
    } else {
      // Not frozen, the echo repeats the last delay time of tape, written
      // over again on every pass.
      v->length = delay_ > 1.f ? delay_ : 1.f;
      v->start = v->head - v->length;
      v->cursor = 1.f;
    }
    v->grains = 0;
    for (const auto& f : fragment_) {
      if (!f.active) continue;
      v->grain_at[v->grains] = f.position;
      v->grain_level[v->grains] = Window(f);
      v->grains++;
    }
  }

  // --- The tape in the flash (2026-11-30) ---------------------------------

  /** Where the record head is, in samples written so far. */
  double TapeHead() const { return tape_.head(); }
  /** Recorded tape that can still be read, in samples. */
  double TapeAvailable() const { return tape_.available(); }
  /** The clock's period in samples, 0 with no clock. */
  float ClockPeriod() const { return clock_period_; }

  /** Copies `count` frames of a `total` frames long stretch of tape that
      ended when the head was at `snap_head`, from frame `first`, as
      interleaved left and right. The stretch stays readable for about twenty
      seconds after, so it can be copied in pieces while the module plays. */
  void CopyTape(float* dst, size_t first, size_t count, size_t total,
                double snap_head) const {
    const double advance = tape_.head() - snap_head;
    for (size_t k = 0; k < count; k++) {
      const size_t i = first + k;
      const size_t back = static_cast<size_t>(advance) + (total - i);
      dst[2 * k] = tape_.Raw(0, back);
      dst[2 * k + 1] = tape_.Raw(1, back);
    }
  }

  /** Puts frames of interleaved tape on a tape just cleared with Init, as if
      they had been recorded: the last one is the newest. Not while the audio
      runs. */
  void LoadFrames(const float* src, size_t frames) {
    for (size_t i = 0; i < frames; i++) tape_.Write(src[2 * i], src[2 * i + 1]);
    // Init put the delay at its start value; the frozen loop is as long as the
    // delay, so it goes to Time right away instead of gliding there.
    int ratio_index;
    float start = TimeSamples(params_.time, sample_rate_, 0.f, &ratio_index);
    const float most = static_cast<float>(tape_.available()) - 64.f;
    if (start > most && most > 48.f) start = most;
    delay_ = target_delay_ = start;
  }

 private:
  struct Fragment {
    bool active;
    double position;   // on the tape, absolute
    float speed;       // tape samples per output sample, < 0 is reverse
    float drift;       // speed factor per sample: a gradual pitch glide
    float phase;       // window, 0..1
    float increment;   // window advance per sample
    float attack, release;  // shares of the window spent fading in and out
    float gain;
    float lag_l, lag_r;    // stereo place: a real delay on the far side
    float gain_l, gain_r;
    // Wow: speed varies by this share, slowly, and a fifth of it fast.
    float wow, wow_phase, wow_inc, flutter_phase, flutter_inc;
    float cut_from, cut_to;  // the gap, in window phase; equal is none
  };

  struct Step {
    Accident accident;
    float value;  // a random choice fixed with the step, e.g. x2 or x1/2
    // Whether the step fails is decided when it plays, not when it is made:
    // it does while gate is under the density of accidents. So Accidents
    // (and the pad) acts at once: turning it up lights up more steps of the
    // same pattern, turning it down puts them out (2026-11-13: before, it
    // only reached the steps as they were made again, a few per pass).
    float gate;
  };

  struct Recipe {  // a fragment before it starts, kept for repeats
    double start;
    float speed;
    float length;
    float drift;  // semitones the fragment glides by, over its length
    float wow;    // cents the pitch undulates by, either way; 0 is steady
    float cut_at, cut_length;  // a gap, as shares of the fragment; 0 is none
  };

  static constexpr float kHalfPi = 1.57079632679f;

  /** The output filter: a low-pass and a high-pass, each a 12 dB state
      variable filter, always running, so crossing the neutral centre of the
      knob never clicks. Below the centre the low-pass closes from 20 kHz to
      200 Hz; above it the high-pass opens from 20 Hz to 6 kHz. Towards the
      ends of the knob the active side gains some resonance (2026-11-30: a
      plain cut was boring), up to Q kFilterQMax; at the centre and on the idle
      side it is a Butterworth (Q 0.707). Called once per block. */
  static constexpr float kFilterQMax = 4.f;
  void UpdateOutputFilter() {
    float f = params_.filter;
    if (fabsf(f - 0.5f) < 0.02f) f = 0.5f;  // a little neutral zone
    float lp = 20000.f, hp = 20.f;
    if (f < 0.5f) lp = 20000.f * powf(0.01f, (0.5f - f) / 0.5f);
    if (f > 0.5f) hp = 20.f * powf(300.f, (f - 0.5f) / 0.5f);
    out_lp_fc_ += 0.3f * (lp - out_lp_fc_);
    out_hp_fc_ += 0.3f * (hp - out_hp_fc_);
    // How far from the centre, 0 at the neutral zone and 1 at the end.
    float depth = (fabsf(f - 0.5f) * 2.f - 0.04f) / 0.96f;
    depth = depth < 0.f ? 0.f : (depth > 1.f ? 1.f : depth);
    const float q_lp = f < 0.5f ? 0.7071f * powf(kFilterQMax / 0.7071f, depth) : 0.7071f;
    const float q_hp = f > 0.5f ? 0.7071f * powf(kFilterQMax / 0.7071f, depth) : 0.7071f;
    const float top = 0.45f * sample_rate_;
    SetOutputSvf(0, fminf(out_lp_fc_, top), q_lp);
    SetOutputSvf(1, fminf(out_lp_fc_, top), 0.7071f);
    SetOutputSvf(2, fminf(out_hp_fc_, top), q_hp);
    SetOutputSvf(3, fminf(out_hp_fc_, top), 0.7071f);
  }

  void SetOutputSvf(int which, float fc, float q) {
    const float w = 3.14159265f * fc / sample_rate_;
    const float g = sinf(w) / cosf(w);  // tan, with the sine and cosine already linked
    const float k = 1.f / q;
    const float a1 = 1.f / (1.f + g * (g + k));
    svf_k_[which] = k;
    svf_a1_[which] = a1;
    svf_a2_[which] = g * a1;
    svf_a3_[which] = g * g * a1;
  }

  /** One sample through stage which (0, 1 low-pass; 2, 3 high-pass) of channel c. */
  float OutputSvf(int which, int c, float v0) {
    float* s = svf_state_[which][c];
    const float v3 = v0 - s[1];
    const float v1 = svf_a1_[which] * s[0] + svf_a2_[which] * v3;
    const float v2 = s[1] + svf_a2_[which] * s[0] + svf_a3_[which] * v3;
    s[0] = 2.f * v1 - s[0];
    s[1] = 2.f * v2 - s[1];
    return which < 2 ? v2 : v0 - svf_k_[which] * v1 - v2;
  }

  void UpdateFreeze() {
    const bool freezing = params_.freeze && !frozen_;
    frozen_ = params_.freeze;
    if (!freezing) return;
    // What was playing stays: Position at the centre is this moment.
    UpdateLoopLength();
    loop_phase_ = 0.f;
    loop_speed_ = params_.reverse ? -params_.loop_speed : params_.loop_speed;
    scrub_back_ = PositionBack(ScrubSpan(), PotPosition());
    cv_jump_ = cv_target_ = CvJump(ScrubSpan());
    jump_gain_ = 1.f;
    cv_mix_ = 1.f;
    loop_start_ = LatestStart() - scrub_back_;
    drag_gain_ = 1.f;
  }

  /** The frozen loop is as long as the delay time: Time is still Time, and
      it changes how long the frozen stretch that repeats is. */
  void UpdateLoopLength() {
    float length = params_.loop_samples > 0.f ? params_.loop_samples : delay_;
    if (length < 0.002f * sample_rate_) length = 0.002f * sample_rate_;
    const float available = static_cast<float>(tape_.available()) - 64.f;
    // Time's loops stay within half the tape, to leave room to scrub; a loop
    // recorded by hand can take nearly all of what there is.
    const float cap = params_.loop_samples > 0.f ? available - 448.f : available * 0.5f;
    if (length > cap) length = cap;
    loop_length_ = length > 64.f ? length : 64.f;
    while (loop_phase_ >= loop_length_) loop_phase_ -= loop_length_;
  }

  /** Frozen, the loop can start anywhere in the last kPositionSeconds of
      recorded tape: a ring of this many samples that ends at the moment of
      the freeze. */
  double ScrubSpan() const {
    double span = tape_.available() - loop_length_ - 128.0;
    const double reach = kPositionSeconds * sample_rate_;
    if (span > reach) span = reach;
    return span > 0.0 ? span : 0.0;
  }
  /** The latest start, the moment of the freeze (nothing is recorded while
      frozen, so the record head stays there). */
  double LatestStart() const { return tape_.head() - 64.0 - loop_length_; }

  /** How far back Position puts the frozen loop. The centre is the
      moment of the freeze, to the left it goes back in time, to the right
      forward, round the ring of the tape from its oldest end: the whole
      travel of the slider is the whole reach once, and both ends meet half
      way back. */
  double PositionBack(double span, float position) const {
    if (span <= 0.0) return 0.0;
    double back = (0.5 - static_cast<double>(position)) * span;
    if (back < 0.0) back += span;
    return back;
  }

  /** Where Position asks for without the CV. */
  float PotPosition() const {
    return params_.position_pot < 0.f ? params_.position : params_.position_pot;
  }

  /** Samples the CV of Position adds to the knob's place, the short way
      round the ring. */
  double CvJump(double span) const {
    if (span <= 0.0) return 0.0;
    double d = PositionBack(span, params_.position) - PositionBack(span, PotPosition());
    if (d > 0.5 * span) d -= span;
    if (d < -0.5 * span) d += span;
    return d;
  }

  void ReadLoop(float wobble, float* out) {
    UpdateLoopLength();
    // The place glides, so exploring does not click: it sounds like tape
    // dragged by hand. The drag is capped at about three octaves up, and
    // the faster it goes the quieter the loop, down to -12 dB, so a big move
    // of Position is still heard, organic, but not loud. It takes the
    // short way round the ring.
    const double span = ScrubSpan();
    double distance = PositionBack(span, PotPosition()) - scrub_back_;
    if (distance > 0.5 * span) distance -= span;
    if (distance < -0.5 * span) distance += span;
    double step = distance * 0.0005;
    const double kMaxDrag = 7.0;  // samples per sample on top of playback
    if (step > kMaxDrag) step = kMaxDrag;
    if (step < -kMaxDrag) step = -kMaxDrag;
    scrub_back_ += step;
    // Across the seam of the ring, between the moment of the freeze and the
    // oldest tape: a splice, so it dips for a moment.
    if (scrub_back_ >= span && span > 0.0) {
      scrub_back_ -= span;
      drag_gain_ = 0.25f;
    } else if (scrub_back_ < 0.0) {
      scrub_back_ = span > 0.0 ? scrub_back_ + span : 0.0;
      if (span > 0.0) drag_gain_ = 0.25f;
    }
    // The end of the loop is where Position is; a change of Time moves
    // its start, gliding like the delay does.
    // The CV part of Position does not drag: it jumps, through a dip of about
    // 2 ms down and 2 ms up so it does not click. Small moves follow at once.
    // Since 2026-12-01 (JKO: a sample and hold on CV2 clicked at every step)
    // a big jump is a crossfade of about 6 ms between the old place and the
    // new one, instead of a dip to silence. While it lasts, CV2 is not read.
    cv_target_ = CvJump(span);
    const double step_jump = fabs(cv_target_ - cv_jump_);
    if (cv_mix_ < 1.f) {
      cv_mix_ = fminf(1.f, cv_mix_ + 1.f / (kCvFadeSeconds * sample_rate_));
    } else if (step_jump <= 48.0) {
      cv_jump_ = cv_target_;
    } else {
      cv_from_ = cv_jump_;
      cv_jump_ = cv_target_;
      cv_mix_ = 0.f;
    }
    jump_gain_ = 1.f;
    auto start_for = [&](double cv) {
      double back = scrub_back_ + cv;
      if (span > 0.0) {
        back = fmod(back, span);
        if (back < 0.0) back += span;
      }
      return LatestStart() - back;
    };
    loop_start_ = start_for(cv_jump_);
    const double old_start = cv_mix_ < 1.f ? start_for(cv_from_) : loop_start_;
    const float drag = static_cast<float>(fabs(step));
    const float duck = fmaxf(0.25f, 1.f / (1.f + 0.6f * drag));
    // Down quickly, back up gently once the pot rests.
    drag_gain_ += (duck - drag_gain_) * (duck < drag_gain_ ? 0.01f : 0.0005f);
    // The speed follows the knob a little late, so a turn does not click.
    const float wanted_speed = params_.reverse ? -params_.loop_speed : params_.loop_speed;
    loop_speed_ += 0.0026f * (wanted_speed - loop_speed_);
    loop_phase_ += loop_speed_;
    while (loop_phase_ >= loop_length_) {
      loop_phase_ -= loop_length_;
      loop_wrapped_ = true;  // a new pass of the echo, for its accidents
    }
    while (loop_phase_ < 0.f) {
      loop_phase_ += loop_length_;
      loop_wrapped_ = true;
    }
    const double at = loop_start_ + loop_phase_ - wobble;
    const float fade = fminf(0.005f * sample_rate_, loop_length_ * 0.25f);
    // The seam: forward, the end fades into what came before the start;
    // backwards, the start fades into what comes after the end.
    const bool backwards = loop_speed_ < 0.f;
    const float into_fade = backwards ? fade - loop_phase_
                                      : loop_phase_ - (loop_length_ - fade);
    const double seam = backwards ? loop_length_ : -loop_length_;
    const double old_at = old_start + loop_phase_ - wobble;
    auto read = [&](int c, double where) {
      float y = tape_.Read(c, where);
      if (into_fade > 0.f) {
        const float w = into_fade / fade;
        y = y * (1.f - w) + tape_.Read(c, where + seam) * w;
      }
      return y;
    };
    for (int c = 0; c < 2; c++) {
      float y = read(c, at);
      if (cv_mix_ < 1.f) {
        y = sqrtf(cv_mix_) * y + sqrtf(1.f - cv_mix_) * read(c, old_at);
      }
      out[c] = y * drag_gain_ * jump_gain_;
    }
  }

  void OnClock() {
    // A clock counts only after three pulses in a row with about the same
    // interval (2026-11-30, JKO: noise from the audio on an unpatched CV1 made
    // false pulses, and Time, a ratio of the pulse, glided with every hit).
    // Once locked, it follows tempo changes, and a stray pulse does not count.
    const float interval = static_cast<float>(since_clock_);
    const bool in_range = interval > 0.002f * sample_rate_ && interval < 4.f * sample_rate_;
    if (clock_period_ > 0.f) {
      if (!in_range || fabsf(interval - clock_period_) > 0.5f * clock_period_) return;
      // The period stays put unless the tempo really moves (2026-11-30, JKO:
      // Time is a ratio of the period, so the jitter of a real clock, a few
      // milliseconds a pulse, moved the delay and glided its pitch, more with a
      // long Time). Within 1.5 % it is ignored; beyond that it follows, half
      // way each pulse.
      const float diff = interval - clock_period_;
      if (fabsf(diff) > 0.015f * clock_period_) clock_period_ += 0.5f * diff;
    } else {
      if (!in_range) {
        clock_run_ = 0;
        last_interval_ = 0.f;
        since_clock_ = 0;
        return;
      }
      clock_run_ = (last_interval_ > 0.f && fabsf(interval - last_interval_) < 0.12f * last_interval_)
                       ? clock_run_ + 1
                       : 0;
      last_interval_ = interval;
      since_clock_ = 0;
      if (clock_run_ < 2) return;
      clock_period_ = interval;
    }
    since_clock_ = 0;
    clock_count_++;
    // The fragments' grid restarts on the clock too: every pulse for values
    // up to a quarter, every n-th for longer ones.
    const float beats = kDivisions[FragmentDivision(params_.fragments)];
    if (beats <= 1.f || clock_count_ % static_cast<uint32_t>(beats + 0.5f) == 0) {
      sync_tick_ = true;
    }
    // Keep the grid locked to the clock: ratios up to x1 restart on every
    // clock, longer ones on every n-th.
    if (ratio_index_ >= 0) {
      const float ratio = kRatios[ratio_index_];
      if (ratio <= 1.f ||
          clock_count_ % static_cast<uint32_t>(ratio + 0.5f) == 0) {
        grid_phase_ = 0.f;
        OnGridBeat();
      }
    }
  }

  void AdvanceGrid() {
    grid_phase_ += 1.f;
    if (grid_phase_ >= target_delay_) {
      grid_phase_ -= target_delay_;
      OnGridBeat();
    }
  }

  void OnGridBeat() {
    const bool tape_range = target_delay_ >= 0.05f * sample_rate_;
    if (tape_range) grid_beats_++;
  }

  /** Envelope follower with automatic sensitivity, only for the LED: an
      attack is a jump well above what has been playing lately, so it works
      the same with a quiet guitar and a 10 Vpp oscillator. Fragments are no
      longer born from attacks (decided 2026-11-06): always the grid. */
  void DetectAttack(float l, float r) {
    const float x = fabsf(0.5f * (l + r));
    const float fast_a = 1.f - expf(-1.f / (0.001f * sample_rate_));
    const float fast_r = 1.f - expf(-1.f / (0.03f * sample_rate_));
    const float slow = 1.f - expf(-1.f / (0.35f * sample_rate_));
    env_fast_ += (x - env_fast_) * (x > env_fast_ ? fast_a : fast_r);
    env_slow_ += (env_fast_ - env_slow_) * slow;
    if (refractory_ > 0) {
      refractory_--;
    } else if (env_fast_ > 2.f * env_slow_ + 0.003f) {
      refractory_ = static_cast<uint32_t>(0.08f * sample_rate_);
      attacks_++;
    }
  }

  // --- Fragments ----------------------------------------------------------

  void ProcessBirths() {
    ProcessHeld();
    ProcessTriggers();
    if (params_.keys_only) {
      clock_period_ = 0.f;
      sync_elapsed_ = 0.f;
      sync_slot_ = 0.f;
      sync_tick_ = false;
      return;
    }
    if (clock_period_ > 0.f) {
      SyncedBirths();
      return;
    }
    sync_elapsed_ = 0.f;
    sync_slot_ = 0.f;
    sync_tick_ = false;
    euclid_step_ = 0;
    if (frozen_) {
      // The pad: fragments overlap without pause, each from a random point of
      // the frozen loop, like Clouds' and Beads' freeze. Nothing plays through
      // the loop in order, so it has no rhythm: short fragments make a cloud.
      stream_next_ -= 1.f;
      if (stream_next_ <= 0.f) {
        // Short fragments need more of them at once to blend into a cloud
        // instead of crackling: from 10 at the shortest to 3 at the longest.
        // 2026-11-29: it was 3 + 7 * (1 - Fragments), up to 10 at once, and
        // from 25 % to 75 % of the knob the fragments blended into a cloud.
        // Now 6 at the shortest down to 3 from half the knob on.
        const float shortness = fmaxf(0.f, 1.f - 2.f * params_.fragments);
        float overlap = kPadOverlap + 3.f * shortness;
        // Towards the bottom of Fragments the cloud settles: the grains get
        // a micro attack and a micro decay around a full body (fade from 0.5,
        // a Hann bell, down to 0.12), so fewer of them are needed and they
        // come and go less; and they read from a narrower window. Not
        // completely still, a little.
        const float settle = fmaxf(0.f, 1.f - params_.fragments / 0.1f);
        const float fade = 0.5f - 0.38f * settle;
        overlap += (4.f - overlap) * settle;
        // Density: the same overlap at 2, thinner below and thicker above.
        overlap *= DensityOverlap() / kOverlap;
        overlap = fminf(kMaxPadOverlap, fmaxf(0.25f, overlap));
        overlap = LongLimit(overlap, FragmentSeconds(params_.fragments, true) * sample_rate_);
        // Like Clouds: short fragments all read from one frozen instant, a
        // window a few times their length, so the timbre stays put and the
        // drone is steady. Longer fragments spread over the whole loop.
        const float centre =
            FragmentSeconds(params_.fragments, true) * sample_rate_;
        float window =
            fmaxf((4.f - 2.5f * settle) * centre, 0.01f * sample_rate_);
        const float most = static_cast<float>(tape_.available()) * 0.5f;
        if (window > most) window = most;
        // A window shorter than the loop sits in its middle; a longer one,
        // for long fragments, reaches back from the end of the loop into
        // older tape.
        const double at = FrozenPoint(window * SpreadPlace());
        const float length = Born() ? Spawn(at, 1.f, fmaxf(overlap, 1.f), fade)
                                    : FragmentSeconds(params_.fragments, true) * sample_rate_;
        stream_next_ = fmaxf(12.f, length / overlap);
      }
      return;
    }
    // The fragments follow the echo, back to back: the delay, chopped. The
    // Position moves where on the tape they read.
    stream_next_ -= 1.f;
    if (stream_next_ <= 0.f) {
      // Short fragments are percussive: they let the hit through.
      const float overlap =
          LongLimit(DensityOverlap(), FragmentSeconds(params_.fragments) * sample_rate_);
      const float length = Born() ? Spawn(LivePoint(), 1.f, overlap, 0.5f, 0.f, 0.08f)
                                  : FragmentSeconds(params_.fragments) * sample_rate_;
      stream_next_ = fmaxf(24.f, length / overlap);
    }
  }

  /** Fragments longer than a second thin out (2026-11-30, JKO: with long
      fragments and a high Density the output saturated, so fewer of them, not
      limited afterwards). Up to 6 at once at a second, down to 3.5 at two (the
      longest Fragments gives); the normal overlap (3) is not touched. */
  float LongLimit(float overlap, float length) const {
    const float seconds = length / sample_rate_;
    if (seconds <= 1.f) return overlap;
    float cap = 6.f - 2.5f * (seconds - 1.f);
    if (cap < 3.5f) cap = 3.5f;
    return overlap < cap ? overlap : cap;
  }

  static constexpr float kDensityNormal = 0.75f;
  // Up to twice the normal overlap (four at once). Three times (six) crackled
  // and then froze the Daisy (JKO, 2026-11-29: "hay que bajar density").
  static constexpr float kDensityMost = 2.f;
  // Frozen, the most fragments at once, whatever Fragments and Density say.
  static constexpr float kMaxPadOverlap = 8.f;

  /** Whether a fragment due on the grid is born: Density's chance, 0 to 0.75
      of the knob (all of them above that). */
  bool Born() {
    const float d = params_.density;
    if (d >= kDensityNormal) return true;
    return d > 0.f && random_.Uniform() < d / kDensityNormal;
  }

  /** With a clock (2026-11-30, JKO): Density, up to half the knob, sets how many
      of the 16 slots of a pattern are born, spread evenly (a Euclidean
      rhythm: 4 of 16 are the quarter notes, 8 the eighth notes, 5 a 3-3-3-3-4
      shape), and from there it adds the extra hit of each slot, from 1 to 2.
      The pattern repeats every 16 slots. Chaos (the Spread knob) frees slots
      from the pattern: the weakest ones first, the downbeat last, and a free
      slot is decided by chance, with the same average density. */
  static constexpr int kPatternSlots = 16;

  /** Spread from 0.2 up: 0 the strict pattern, 1 all slots free. */
  float Chaos() const {
    const float c = (params_.spread - 0.2f) / 0.8f;
    return c < 0.f ? 0.f : (c > 1.f ? 1.f : c);
  }

  bool EuclidBorn(int step, float chaos) {
    const float d = params_.density > 1.f ? 1.f : params_.density;
    const float share = d >= 0.5f ? 1.f : d / 0.5f;
    const int hits = static_cast<int>(share * kPatternSlots + 0.5f);
    if (hits <= 0) return false;
    // The order slots are freed in: the off beats first, the downbeat last.
    static const uint8_t kRank[kPatternSlots] = {15, 7, 11, 3, 13, 5, 9, 1,
                                                 14, 6, 10, 2, 12, 4, 8, 0};
    const int freed = static_cast<int>(chaos * kPatternSlots + 0.5f);
    if (kRank[step] < freed) return random_.Uniform() < static_cast<float>(hits) / kPatternSlots;
    return (step * hits) % kPatternSlots < hits;
  }

  float SyncedOverlap() const {
    const float d = params_.density > 1.f ? 1.f : params_.density;
    return d <= 0.5f ? 1.f : 1.f + (d - 0.5f) / 0.5f;
  }

  /** How many fragments sound at once: kOverlap up to 0.75 of the knob, then
      up to three times that (six) at the end. */
  float DensityOverlap() const {
    const float d = params_.density > 1.f ? 1.f : params_.density;
    if (d <= kDensityNormal) return kOverlap;
    return kOverlap * powf(kDensityMost, (d - kDensityNormal) / (1.f - kDensityNormal));
  }

  /** Not frozen, where the fragments read: with the echo, moved by the
      Position. */
  double LivePoint() const { return tape_.head() - delay_ - PositionOffset(); }

  /** Where a place on the stretch that repeats is, 0..1: frozen, the frozen
      loop (which Position moves); otherwise the last delay time of
      tape, from where the echo reads towards the record head. */
  double Place(float place) const {
    if (params_.place_seconds > 0.f) {
      // The last seconds of tape, ending where the loop (frozen) or the echo
      // (live) ends, so Position moves them back along the tape.
      double span = static_cast<double>(params_.place_seconds) * sample_rate_;
      const double most = tape_.available() - 192.0;
      if (span > most) span = most > 0.0 ? most : 0.0;
      const double end = frozen_ ? loop_start_ + loop_length_ : LivePoint() + delay_;
      return end - span + static_cast<double>(place) * span;
    }
    if (frozen_) return loop_start_ + static_cast<double>(place) * loop_length_;
    return LivePoint() + static_cast<double>(place) * delay_;
  }

  /** How long a key's fragment lasts: Fragments, or its note value with a
      clock. */
  float TriggerLength() const {
    if (clock_period_ > 0.f) {
      return kDivisions[FragmentDivision(params_.fragments)] * clock_period_;
    }
    return FragmentSeconds(params_.fragments, frozen_) * sample_rate_;
  }

  /** Keys held down: each triggers again from its place every fragment
      length. The place is on the stretch that repeats, so frozen it loops
      the same bit of tape, and otherwise it follows the echo. */
  void ProcessHeld() {
    if (params_.note_env < 0.f || note_level_ <= 0.001f) {
      // Keys that were let go have nothing left to fade.
      for (int i = 0; i < holding_; i++) {
        if (!held_[i].down) held_[i--] = held_[--holding_];
      }
    }
    for (int i = 0; i < holding_; i++) {
      Held& h = held_[i];
      h.next -= 1.f;
      if (h.next > 0.f) continue;
      // Density on a held key: the note always repeats every fragment, and
      // Density only brings the repeats closer, from 1 up to 4 overlapping
      // at the end of the knob, sharing the level.
      const float d = params_.density > 1.f ? 1.f : params_.density;
      const float rate = 1.f + 3.f * d;
      Trigger(h.place, h.velocity, 1.f / sqrtf(rate));
      h.next += fmaxf(TriggerLength() / rate, 24.f);
    }
  }

  /** The keys' fragments: each trigger lets a few be born, spread in time
      over a fragment's length by Spread, one per sample at most. */
  void ProcessTriggers() {
    for (int i = 0; i < pending_; i++) {
      Pending& p = waiting_[i];
      p.wait -= 1.f;
      if (p.wait > 0.f) continue;
      Spawn(p.at, p.level, 1.f, 0.5f, p.length, 0.3f);
      waiting_[i] = waiting_[--pending_];
      return;
    }
  }

  /** A random point to read from in a window of the frozen loop. A window
      shorter than the loop sits in its middle; a longer one, for long
      fragments, reaches back from the end of the loop into older tape. */
  /** Frozen, Spread also opens where the fragments read: at 0 all from one
      point (a repeat, like a buffer repeat); from half way as it always was. */
  float SpreadPlace() const { return fminf(1.f, 2.f * params_.spread); }

  double FrozenPoint(float window) {
    const float most = static_cast<float>(tape_.available()) * 0.5f;
    if (window > most) window = most;
    if (window <= loop_length_) {
      // The fragments are born around where the frozen loop is playing now
      // (2026-11-30): the loop's speed carries them over the stretch, and at
      // STOP they all leave from the same point. A window that reaches past
      // the ends wraps around the loop.
      // Spread opens the following: at 0 they all leave from the middle of the
      // loop, whatever its speed (a repeat); as Spread opens, the point moves
      // to where the loop is playing (2026-11-30).
      const double middle = 0.5 * loop_length_;
      double delta = loop_phase_ - middle;
      if (delta > middle) delta -= loop_length_;
      if (delta < -middle) delta += loop_length_;
      double at = middle + SpreadPlace() * delta - 0.5 * window + random_.Uniform() * window;
      while (at < 0.0) at += loop_length_;
      while (at >= loop_length_) at -= loop_length_;
      return loop_start_ + at;
    }
    return loop_start_ + loop_length_ - window + random_.Uniform() * window;
  }

  /** With a clock the fragments are rhythmic: each is born on the pulse of
      its note value and lasts that long, and the grid restarts with the
      clock so it never drifts. Spread mixes in the neighbouring values, so
      it loosens up but stays on the grid. Frozen too: the frozen tape
      played in time, from random points. */
  void SyncedBirths() {
    sync_elapsed_ += 1.f;
    bool due = sync_elapsed_ >= sync_slot_;
    if (sync_tick_) {
      sync_tick_ = false;
      // Unless one was born just now, a little early: then that one counts.
      if (sync_elapsed_ > 0.3f * sync_slot_) due = true;
    }
    if (!due) return;
    int division = FragmentDivision(params_.fragments);
    const float spread = params_.spread;
    const float chaos = Chaos();
    if (random_.Uniform() < 0.8f * chaos) {
      const int far = random_.Uniform() < (spread - 0.6f) * 1.25f ? 2 : 1;
      division += random_.Uniform() < 0.5f ? -far : far;
      if (division < 0) division = 0;
      if (division > kNumDivisions - 1) division = kNumDivisions - 1;
    }
    const float slot = kDivisions[division] * clock_period_;
    sync_slot_ = slot;
    sync_elapsed_ = 0.f;
    const int pattern_step = euclid_step_;
    euclid_step_ = (euclid_step_ + 1) % kPatternSlots;
    if (!EuclidBorn(pattern_step, chaos)) return;
    // Density above 0.75 stacks more at once: the factor over the normal one.
    const float overlap = SyncedOverlap();
    const double window = fmaxf(4.f * slot, 0.01f * sample_rate_) * SpreadPlace();
    const double at = frozen_ ? FrozenPoint(window) : LivePoint();
    Spawn(at, 1.f, overlap, 0.5f, slot, 0.3f);
    // The others are born later in the same slot, each from its own point,
    // so they stack on each other.
    float extra = overlap - 1.f;
    while (extra > 0.f && pending_ < kMaxTriggers) {
      if (extra < 1.f && random_.Uniform() >= extra) break;
      Pending& p = waiting_[pending_++];
      p.at = frozen_ ? FrozenPoint(window) : LivePoint();
      // The extra hit falls on the off beat; Chaos scatters it over the slot.
      p.wait = slot * (0.5f + chaos * (random_.Uniform() - 0.5f));
      p.level = 1.f / overlap;
      p.length = slot;
      extra -= 1.f;
    }
  }

  /** Not frozen, how much further back than the echo the fragments read. At
      the centre they read with the echo; to the left, older tape, up to
      kPositionSeconds further back (finer near the centre); to the right, fresher, up to
      right behind the record head. The rhythm stays Time's. */
  double PositionOffset() const {
    const float e = 2.f * (params_.position - 0.5f);
    if (e >= 0.f) return -static_cast<double>(e * delay_);
    double most = tape_.available() - delay_ - 0.05 * sample_rate_;
    if (most > kPositionSeconds * sample_rate_) most = kPositionSeconds * sample_rate_;
    return most > 0.0 ? e * e * most : 0.0;
  }

  float PickSemitones() {
    // Intervals: none at noon, -12 to the left, +12, then +7, then +24 to the
    // right.
    const float v = params_.intervals;
    float d = fabsf(v - 0.5f) * 2.f;
    d = d < 0.04f ? 0.f : (d - 0.04f) / 0.96f;
    if (d <= 0.f) return 0.f;
    const float u = random_.Uniform();
    if (v < 0.5f) return u < d * 0.85f ? -12.f : 0.f;
    const float w0 = fmaxf(0.1f, 1.f - d);
    const float w12 = d;
    const float w7 = fmaxf(0.f, (d - 0.4f) / 0.6f) * 0.7f;
    const float w24 = fmaxf(0.f, (d - 0.7f) / 0.3f) * 0.6f;
    float pick = u * (w0 + w12 + w7 + w24);
    if ((pick -= w0) < 0.f) return 0.f;
    if ((pick -= w12) < 0.f) return 12.f;
    if ((pick -= w7) < 0.f) return 7.f;
    return 24.f;
  }

  /** Starts a fragment reading from start (absolute tape position). Returns
      its length, so the caller knows when the next one is due.
      overlap: how many sound at once, to keep the level even.
      fade: the share of the window fading in and again out, 0.5 a bell.
      length: in samples, or 0 for Fragments' zone, varied by Spread.
      percussive: fragments shorter than this many seconds get a percussive
      shape instead, so the hit gets through; 0 never. */
  float Spawn(double start, float level, float overlap, float fade,
              float length = 0.f, float percussive = 0.f) {
    Recipe recipe;
    if (length > 0.f) {
      recipe.length = length;
    } else {
      // Spread scales how much the lengths vary: half way is how it always
      // was, 0 is every fragment the same, all the way twice as much.
      const float centre =
          FragmentSeconds(params_.fragments, frozen_) * sample_rate_;
      const float spread =
          FragmentSpread(params_.fragments, frozen_) * 2.f * params_.spread;
      recipe.length = centre * exp2f(spread * random_.Bipolar());
    }
    recipe.speed = exp2f((PickSemitones() + params_.pitch) / 12.f);
    float stop_share = 1.f;
    if (frozen_) {
      // Frozen, each fragment is born with the speed the loop is playing at
      // (2026-12-01, JKO): slower, faster or backwards, like the loop. The
      // speed of the moment is kept, so the ones already sounding finish as
      // they were. Near STOP they are born quieter and at STOP none is born,
      // like a stopped tape (JKO: "los granos en stop no deberían sonar").
      stop_share = fminf(1.f, fabsf(loop_speed_) / kStopFade);
      if (stop_share < 0.01f) return recipe.length;
      const float magnitude = fmaxf(fabsf(loop_speed_), kGrainSpeedFloor);
      recipe.speed *= loop_speed_ < 0.f ? -magnitude : magnitude;
    }
    recipe.drift = 0.f;
    recipe.wow = 0.f;
    recipe.cut_at = recipe.cut_length = 0.f;
    recipe.start = start;
    const float gain = stop_share * level / overlap;  // Start evens it out by the window's shape

    // The error pattern decides this fragment's accident. In S each channel
    // has its own: the right one takes the step half a pattern away, so the
    // pattern keeps its pace and the two tracks wear differently.
    const Step step = Live(pattern_[step_]);
    const Step other = Live(pattern_[(step_ + kPatternSteps / 2) % kPatternSteps]);
    step_++;
    if (step_ >= kPatternSteps) {
      step_ = 0;
      MutatePattern();
    }
    if (!params_.stereo) {
      float g = gain;
      Wear(step, &recipe, &g, 0);
      Start(recipe, g, fade, percussive, -1);
      return recipe.length;
    }
    // S: the same fragment, in the same place of the stereo field as in M,
    // split into its two tracks, each with its own accident. Where neither
    // has one, it sounds just like M.
    Recipe right = recipe;
    float gain_l = gain, gain_r = gain;
    Wear(step, &recipe, &gain_l, 0);
    Wear(other, &right, &gain_r, 1);
    const float pan = random_.Bipolar() * SpreadPlace();
    Start(recipe, gain_l, fade, percussive, 0, pan);
    Start(right, gain_r, fade, percussive, 1, pan);
    return recipe.length;
  }

  /** What a step of the error pattern does to a fragment. track: 0, or 1
      for the right channel in S, so each repeats its own last fragment. */
  void Wear(const Step& step, Recipe* fragment, float* level, int track) {
    Recipe& recipe = *fragment;
    float& gain = *level;
    switch (step.accident) {
      case kReverse:
        recipe.speed = -recipe.speed;
        break;
      case kDrift:
        // A gradual glide up or down to a random interval, fixed with the
        // step, like a tape motor speeding up or dragging.
        recipe.drift = (step.value * 2.f - 1.f) * kDriftSemitones * AccidentDepth();
        break;
      case kSpeed:
        recipe.speed *= exp2f((step.value < 0.5f ? 1.f : -1.f) * AccidentDepth());
        break;
      case kDropout:
        gain *= 1.f - AccidentDepth() * (step.value < 0.6f ? 1.f : 0.8f);
        break;
      case kJump: {
        double span = fmin(tape_.available() - 256.0,
                           4.0 * AccidentDepth() * sample_rate_);
        if (frozen_ && span > loop_length_) span = loop_length_;  // never out of the loop
        if (span > 0.0) recipe.start = tape_.head() - 128.0 - step.value * span;
        break;
      }
      case kRepeat:
        if (has_last_[track]) recipe = last_[track];
        break;
      case kLength:
        recipe.length *= powf(step.value < 0.5f ? 0.3f : 2.5f, AccidentDepth());
        break;
      case kWow:
        // Gentle on its own, about 20 cents; Accidents takes it up to 50. Twice as
        // deep in Degraded, so in between as deep as its share of the wow.
        recipe.wow = 48.f * AccidentDepth() * (0.6f + 0.4f * step.value) *
                     (1.f + deep_wow_);
        break;
      case kCut:
        recipe.cut_at = 0.1f + 0.6f * random_.Uniform();
        recipe.cut_length = (0.08f + 0.25f * step.value) * AccidentDepth();
        break;
      case kDip:
        gain *= 1.f - AccidentDepth() * (0.65f - 0.35f * step.value);
        break;
      default:
        break;
    }
    last_[track] = recipe;
    has_last_[track] = true;
  }

  /** side: -1 both channels, at a random place in the stereo field; 0 or 1,
      only the left or the right track of a fragment at pan, for S. */
  void Start(const Recipe& recipe, float gain, float fade, float percussive,
             int side, float pan = 0.f) {
    // Keep the whole read inside recorded tape: no time travel past the
    // record head (Beads' "light cones").
    const float end_speed =
        fabsf(recipe.speed) * exp2f(recipe.drift / 12.f);
    const float wow = recipe.wow * 0.000578f;  // cents to a share of speed
    const float travel = fmaxf(fabsf(recipe.speed), end_speed) *
                         recipe.length * (1.f + 1.2f * wow);
    double start = recipe.start;
    const double latest = tape_.head() - 64.0 - travel;
    if (start > latest) start = latest;
    if (start < tape_.oldest()) start = tape_.oldest();

    Fragment* f = nullptr;
    int busy = 0;
    for (auto& candidate : fragment_) {
      if (candidate.active) {
        busy++;
      } else if (!f) {
        f = &candidate;
      }
    }
    if (busy >= kActiveLimit) f = nullptr;
    if (!f) {  // all busy: take the one closest to its end
      f = &fragment_[0];
      for (auto& candidate : fragment_) {
        if (candidate.phase > f->phase) f = &candidate;
      }
    }
    f->active = true;
    f->speed = recipe.speed;
    f->position = recipe.speed < 0.f ? start + travel : start;
    f->drift = exp2f(recipe.drift / 12.f / fmaxf(recipe.length, 16.f));
    f->phase = 0.f;
    f->increment = 1.f / fmaxf(recipe.length, 16.f);
    // Short fragments, percussive: in in a millisecond and a half, then a long
    // decay, so the attack of the material on the tape gets through instead
    // of drowning in a bell. Twice as long, back to the bell.
    f->attack = f->release = fade;
    if (params_.grain_shape >= 0.f) {
      ShapeWindow(params_.grain_shape, fade, &f->attack, &f->release);
      // Edges of at least 2 ms, as a safety (2026-11-30, JKO): the pulse, ramp
      // and saw edges are a share of the fragment, which for a short one is a
      // few samples, and cutting a snare or a hi-hat there clicks.
      const float edge = fminf(0.5f, 0.002f * sample_rate_ / fmaxf(recipe.length, 16.f));
      if (f->attack < edge) f->attack = edge;
      if (f->release < edge) f->release = edge;
    } else if (percussive > 0.f) {
      const float seconds = recipe.length / sample_rate_;
      float p = (2.f * percussive - seconds) / percussive;
      p = p < 0.f ? 0.f : (p > 1.f ? 1.f : p);
      const float attack = fminf(0.1f, 0.0015f * sample_rate_ / fmaxf(recipe.length, 16.f));
      f->attack = fade + (attack - fade) * p;
      f->release = fade + (0.65f - fade) * p;
    }
    // Overlapping windows add up to overlap times their mean: a smooth fade
    // of share a has a mean of a / 2, so the mean is 1 - (attack+release)/2.
    f->gain = gain / (1.f - 0.5f * (f->attack + f->release));
    // The wow lasts at least about a cycle and a half in the fragment, so
    // short fragments waver faster: 0.7 to 6 Hz. The flutter, 10 to 14 Hz.
    f->wow = wow;
    f->cut_from = recipe.cut_at;
    f->cut_to = recipe.cut_at + recipe.cut_length;
    const float seconds = recipe.length / sample_rate_;
    f->wow_inc = fminf(6.f, fmaxf(0.7f, 1.5f / fmaxf(seconds, 0.01f))) / sample_rate_;
    f->flutter_inc = (10.f + 4.f * random_.Uniform()) / sample_rate_;
    f->wow_phase = random_.Uniform();
    f->flutter_phase = random_.Uniform();

    // Stereo place: a real delay of up to 0.8 ms on the far side, plus a
    // little level difference, so each fragment comes from somewhere.
    // Spread at 0: every fragment in the centre, so they repeat identical.
    if (side < 0) pan = random_.Bipolar() * SpreadPlace();
    const float lag = fabsf(pan) * 0.0008f * sample_rate_;
    f->lag_l = pan > 0.f ? lag : 0.f;
    f->lag_r = pan < 0.f ? lag : 0.f;
    f->gain_l = pan > 0.f ? 1.f - kPanLevel * pan : 1.f;
    f->gain_r = pan < 0.f ? 1.f + kPanLevel * pan : 1.f;
    // In S, each track plays on its own channel only.
    if (side == 0) f->gain_r = 0.f;
    if (side == 1) f->gain_l = 0.f;
  }

  /** A cheap sine for the wow, a parabola per half cycle: sinf for every
      fragment and every sample is too much for the module. phase 0..1. */
  static float Wave(float phase) {
    const float x = 2.f * phase - 1.f;
    return 4.f * x * (1.f - fabsf(x));
  }

  /** The window of a fragment by its shape. Pulse: a flat body with a micro
      attack and decay. Ramp: it rises over the whole fragment and stops.
      Triangle: the bell the caller asks for (fade). Saw: it starts at once
      and falls over the whole fragment. In between, the neighbours blend. */
  static void ShapeWindow(float shape, float fade, float* attack, float* release) {
    constexpr float kEdge = 0.02f;
    constexpr float kFull = 0.98f;
    float a, r;
    if (shape < 1.f / 3.f) {
      const float t = shape * 3.f;
      a = kEdge + (kFull - kEdge) * t;
      r = kEdge;
    } else if (shape < 2.f / 3.f) {
      const float t = (shape - 1.f / 3.f) * 3.f;
      a = kFull + (fade - kFull) * t;
      r = kEdge + (fade - kEdge) * t;
    } else {
      const float t = fminf(1.f, (shape - 2.f / 3.f) * 3.f);
      a = fade + (kEdge - fade) * t;
      r = fade + (kFull - fade) * t;
    }
    *attack = a;
    *release = r;
  }

  /** Smooth fade in, full body, smooth fade out. With both at 0.5 it is a
      Hann window; smaller, a micro attack and a micro decay; percussive, a
      very short attack and a long decay. */
  static float Window(const Fragment& f) {
    float window = f.gain;
    if (f.phase < f.attack) {
      window *= FadeShape(f.phase / f.attack);
    } else if (1.f - f.phase < f.release) {
      window *= FadeShape((1.f - f.phase) / f.release);
    }
    if (f.cut_to > f.cut_from) {
      // The gap opens and closes in 2 ms: abrupt, but without a click.
      const float ramp = 96.f * f.increment;  // 2 ms
      const float into = fminf(f.phase - f.cut_from, f.cut_to - f.phase);
      if (into > 0.f) window *= into < ramp ? 1.f - into / ramp : 0.f;
    }
    return window;
  }

  void ProcessFragments(float wobble, float* out) {
    for (auto& f : fragment_) {
      if (!f.active) continue;
      const float window = Window(f);
      if (window > 0.f) {
        const double at = f.position - wobble;
        // In LR each track plays on one channel only (the other gain is 0):
        // reading the other would cost the same and add nothing.
        if (f.gain_l != 0.f) out[0] += window * f.gain_l * tape_.Read(0, at - f.lag_l);
        if (f.gain_r != 0.f) out[1] += window * f.gain_r * tape_.Read(1, at - f.lag_r);
        if (f.wow > 0.f) {
          // The faintest hiss, shaped by the fragment, as tape rubbing.
          out[0] += window * 0.002f * random_.Bipolar();
          out[1] += window * 0.002f * random_.Bipolar();
        }
      }
      float speed = f.speed;
      if (f.wow > 0.f) {
        f.wow_phase += f.wow_inc;
        if (f.wow_phase >= 1.f) f.wow_phase -= 1.f;
        f.flutter_phase += f.flutter_inc;
        if (f.flutter_phase >= 1.f) f.flutter_phase -= 1.f;
        speed *= 1.f + f.wow * (Wave(f.wow_phase) + 0.2f * Wave(f.flutter_phase));
      }
      f.position += speed;
      f.speed *= f.drift;  // 1 unless the fragment drifts
      f.phase += f.increment;
      if (f.phase >= 1.f) f.active = false;
    }
  }

  // --- Error pattern ------------------------------------------------------

  /** The blend of the characters as one: how many steps get an accident,
      and how likely each accident is, from every character in the blend by
      its share. */
  void Blend() {
    density_ = 0.f;
    for (int k = 0; k < kNumAccidents; k++) accident_[k] = 0.f;
    float wow = 0.f, deep = 0.f;
    for (int i = 0; i < kNumAlgorithms; i++) {
      const Algorithm& a = kAlgorithms[i];
      if (mix_[i] <= 0.f || a.density <= 0.f) continue;
      float total = 0.f;
      for (int k = 1; k < kNumAccidents; k++) total += a.weight[k];
      if (total <= 0.f) continue;
      const float share = mix_[i] * a.density;
      density_ += share;
      for (int k = 1; k < kNumAccidents; k++) {
        accident_[k] += share * a.weight[k] / total;
      }
      const float w = share * a.weight[kWow] / total;
      wow += w;
      if (i == kDegraded) deep += w;
    }
    deep_wow_ = wow > 0.f ? deep / wow : 0.f;
  }

  Step NewStep() {
    Step step = {kNone, random_.Uniform(), random_.Uniform()};
    float total = 0.f;
    for (int k = 1; k < kNumAccidents; k++) total += accident_[k];
    if (total <= 0.f) return step;
    float pick = random_.Uniform() * total;
    for (int k = 1; k < kNumAccidents; k++) {
      pick -= accident_[k];
      if (pick < 0.f) {
        step.accident = static_cast<Accident>(k);
        break;
      }
    }
    return step;
  }

  /** The step as it plays now: its accident, if the density lets it fail. */
  Step Live(const Step& step) const {
    Step now = step;
    if (step.gate >= Density(params_.accidents)) now.accident = kNone;
    return now;
  }

  /** How many steps fail. The pad picks the character, Accidents how much
      of it: at 0 nothing fails, clean whatever the pad says (JKO,
      2026-11-13: "Intensity 0 para mí es Clean", Intensity being Accidents now); all the way, the
      character's own density plus up to 65 % more (as Accidents at 100 %
      always was). Clean stays clean. */
  /** How deep the accidents go, 0.1 at the bottom of Intensity to 0.45 at the top
      (JKO: Intensity is a depth more than a frequency; and they are details
      that happen now and then, they must never wreck a loop, so even the top
      is not a full depth). 2026-12-03 (JKO): they felt too strong, it was
      0.2 to 0.7. */
  float AccidentDepth() const { return 0.1f + 0.35f * params_.accidents; }

  float Density(float amount) const {
    if (density_ <= 0.f) return 0.f;
    // 2026-11-30 (JKO): how often is subtle and hardly depends on Intensity
    // (6 % to 12 % of the steps plus a quarter of the character's own density,
    // never over 20 %); at 0 all is clean. Intensity is mostly depth: AccidentDepth.
    const float on = amount < 0.05f ? amount / 0.05f : 1.f;
    const float share = 0.06f + 0.06f * amount + 0.25f * density_;
    return on * (share < 0.2f ? share : 0.2f);
  }

  void GeneratePattern(float) {
    for (auto& step : pattern_) step = NewStep();
    for (auto& step : echo_pattern_) step = NewStep();
  }

  /** A living loop: every time round a few steps change. Accidents makes it many
      more, and more of them accidents. */
  void MutatePattern() { Mutate(pattern_); }
  void Mutate(Step* pattern) {
    const float rate = 0.06f + 0.15f * params_.accidents;
    for (int i = 0; i < kPatternSteps; i++) {
      if (random_.Uniform() < rate) pattern[i] = NewStep();
    }
  }

  // --- The echo's accidents (2026-11-13) -----------------------------------
  // The pad is a general layer of accidents, like Tape is of wear: on the
  // fragments and on the echo. The echo has no fragments, so each repetition
  // (each pass of Time, or of the frozen loop) is one: it takes a step of its
  // own pattern, of the same character, and suffers it whole, fading in and
  // out of it in a few milliseconds. In LR each channel takes its own step.
  // Below 50 ms (micro) the repetitions are too short to have one each, so
  // they are grouped into passes of about 100 ms: with Time at its minimum
  // the echo is nearly the direct sound, and the pad breaks it in line.

  struct EchoWear {
    Accident type;
    double offset;   // where it reads, from where the echo would
    double moved;    // how far its own speed has taken it so far
    float speed;     // tape samples per sample: -1 reverse, 2, 0.5
    float ratio;     // drift: the speed it glides to by the end of the pass
    float gain;      // dip and dropout
    float cut_from, cut_to;  // the gap, as shares of the pass
    float stutter;   // length: it repeats its first this many samples
    float wow, wow_rate;     // depth in samples, cycles per sample
  };

  bool EchoMoves(const EchoWear& e) const {
    return e.type == kReverse || e.type == kSpeed || e.type == kDrift ||
           e.type == kJump || e.type == kRepeat || e.type == kLength ||
           e.type == kWow;
  }

  void SetWear(EchoWear* wear, const Step& step) {
    EchoWear& e = *wear;
    e = EchoWear{};
    e.type = step.accident;
    e.speed = e.ratio = 1.f;
    e.gain = 1.f;
    const float len = echo_len_;
    switch (step.accident) {
      case kReverse:
        e.speed = -1.f;
        // Backwards from the newest tape at the start of the pass.
        e.offset = frozen_ ? len : delay_ - 64.f;
        break;
      case kSpeed:
        e.speed = exp2f((step.value < 0.5f ? 1.f : -1.f) * AccidentDepth());
        // Faster than the tape is written: start far enough back that it
        // never reads past the record head (grouped micro passes).
        if (e.speed > 1.f && !frozen_) e.offset = fminf(0.f, delay_ - len) - 64.f;
        break;
      case kDrift:
        e.ratio = exp2f((step.value * 2.f - 1.f) * kDriftSemitones * AccidentDepth() / 12.f);
        if (e.ratio > 1.f && !frozen_) e.offset = fminf(0.f, delay_ - len) - 64.f;
        break;
      case kDropout:
        e.gain = 1.f - AccidentDepth() * (step.value < 0.6f ? 1.f : 0.8f);
        break;
      case kDip:
        e.gain = 1.f - AccidentDepth() * (0.65f - 0.35f * step.value);
        break;
      case kJump: {
        double span = fmin(4.0 * AccidentDepth() * sample_rate_,
                           tape_.available() - delay_ - len - 256.0);
        if (frozen_ && span > loop_length_) span = loop_length_;  // never out of the loop
        if (span > 0.0) e.offset = -random_.Uniform() * span;
        else e.type = kNone;
        break;
      }
      case kRepeat:
        e.offset = -len;  // the repetition before, again
        break;
      case kLength:
        e.stutter = len * (1.f - AccidentDepth() * (step.value < 0.5f ? 0.7f : 0.5f));
        break;
      case kWow: {
        const float cents = 48.f * AccidentDepth() *
                            (0.6f + 0.4f * step.value) * (1.f + deep_wow_);
        const float seconds = len / sample_rate_;
        const float hz = fminf(6.f, fmaxf(0.7f, 1.5f / seconds));
        e.wow_rate = hz / sample_rate_;
        e.wow = cents * 0.000578f * sample_rate_ / (6.2831853f * hz);
        break;
      }
      case kCut:
        e.cut_from = 0.1f + 0.6f * random_.Uniform();
        e.cut_to = e.cut_from + (0.08f + 0.25f * step.value) * AccidentDepth();
        break;
      default:
        e.type = kNone;
        break;
    }
  }

  /** The shortest pass: 100 ms when Time is micro, so passes are grouped. */
  float MinEchoPass() const {
    const float unit = frozen_ ? loop_length_ : delay_;
    return unit < 0.05f * sample_rate_ ? 0.1f * sample_rate_ : 0.f;
  }

  void StartEchoPass() {
    const float least = MinEchoPass();
    if (frozen_) {
      // Whole times round the loop.
      const float rounds = least > 0.f ? ceilf(least / loop_length_) : 1.f;
      echo_len_ = rounds * loop_length_;
    } else {
      echo_len_ = fmaxf(delay_, least);
    }
    echo_pos_ = 0.f;
    const Step step = Live(echo_pattern_[echo_step_]);
    const Step other = Live(echo_pattern_[(echo_step_ + kPatternSteps / 2) % kPatternSteps]);
    echo_step_++;
    if (echo_step_ >= kPatternSteps) {
      echo_step_ = 0;
      Mutate(echo_pattern_);
    }
    SetWear(&wear_[0], step);
    if (params_.stereo) {
      SetWear(&wear_[1], other);
    } else {
      wear_[1] = wear_[0];
    }
  }

  void WearEcho(float wobble, float* echo) {
    // Passes: each pass of Time, or each time round the frozen loop.
    if (frozen_ != echo_frozen_) {
      echo_frozen_ = frozen_;
      loop_wrapped_ = false;
      StartEchoPass();
    } else if (frozen_) {
      // A new pass when the loop comes round, once the pass is long enough.
      echo_pos_ += 1.f;
      const bool due = loop_wrapped_ && echo_pos_ >= MinEchoPass();
      loop_wrapped_ = false;
      if (due) StartEchoPass();
    } else {
      echo_pos_ += 1.f;
      if (echo_pos_ >= echo_len_) StartEchoPass();
    }
    if (wear_[0].type == kNone && wear_[1].type == kNone) return;
    const float len = echo_len_;
    const float p = echo_pos_;
    // In and out of the accident in up to 5 ms.
    const float fade = fmaxf(1.f, fminf(0.005f * sample_rate_, 0.25f * len));
    const float w = fmaxf(0.f, fminf(1.f, fminf(p / fade, (len - p) / fade)));
    const double base = frozen_ ? loop_start_ + loop_phase_ - wobble
                                : tape_.head() - delay_ - wobble;
    const double newest = tape_.head() - 64.0;
    for (int c = 0; c < 2; c++) {
      EchoWear& e = wear_[c];
      if (e.type == kNone) continue;
      // Where both channels share one, the right one follows the left.
      if (c == 1 && !params_.stereo) e.moved = wear_[0].moved;
      float gain = 1.f - (1.f - e.gain) * w;
      if (e.cut_to > e.cut_from) {
        const float share = p / len;
        const float ramp = 0.0005f * sample_rate_ / len;
        const float into = fminf(share - e.cut_from, e.cut_to - share);
        if (into > 0.f) gain *= into < ramp ? 1.f - into / ramp : 0.f;
      }
      if (EchoMoves(e)) {
        float speed = e.speed;
        if (e.type == kDrift) speed = 1.f + (e.ratio - 1.f) * p / len;
        if (c == 0 || params_.stereo) e.moved += speed - 1.f;
        double off = e.offset + e.moved;
        float stutter_gain = 1.f;
        if (e.type == kLength && e.stutter > 1.f) {
          const float q = fmodf(p, e.stutter);
          off = q - p;
          const float r = fmaxf(1.f, fminf(0.0015f * sample_rate_, 0.25f * e.stutter));
          stutter_gain = fmaxf(0.f, fminf(1.f, fminf(q / r, (e.stutter - q) / r)));
        }
        if (e.type == kWow) {
          off += e.wow * sinf(6.2831853f * e.wow_rate * p);
        }
        double at = base + off;
        if (frozen_ && e.type != kJump && loop_length_ > 1.f) {
          double rel = fmod(at - loop_start_, static_cast<double>(loop_length_));
          if (rel < 0.0) rel += loop_length_;
          at = loop_start_ + rel;
        }
        if (at > newest) at = newest;
        const float a = tape_.Read(c, at) * stutter_gain;
        echo[c] = echo[c] * (1.f - w) + a * w;
      }
      echo[c] *= gain;
    }
  }

  float sample_rate_ = kSampleRate;
  Params params_;
  Tape tape_;
  Random random_;

  float delay_ = 0.f;
  float target_delay_ = 0.f;
  int ratio_index_ = -1;

  Fragment fragment_[kMaxFragments] = {};
  float stream_next_ = 0.f;  // fragments stream, or the frozen pad
  struct Pending {  // a key's fragment, waiting to be born
    double at;
    float wait, level, length;
  };
  Pending waiting_[kMaxTriggers] = {};
  int pending_ = 0;
  struct Held {  // a key held down, looping its place
    int key;
    float place, velocity, next;
    bool down;  // false: already let go, but still born while its release lasts
  };
  Held held_[kMaxHeld] = {};
  int holding_ = 0;
  float sync_elapsed_ = 0.f;  // with a clock: since the last fragment...
  float sync_slot_ = 0.f;     // ...and how long its note value is
  bool sync_tick_ = false;    // a clock pulse on the fragments' grid
  int clock_run_ = 0;         // consecutive pulses with a steady interval, to lock a clock
  float last_interval_ = 0.f;
  int euclid_step_ = 0;       // with a clock: which of the 16 slots of the pattern is next
  Recipe last_[2] = {};  // the last fragment of each track, for repeats
  bool has_last_[2] = {false, false};

  float wobble_phase_ = 0.f, flutter_phase_ = 0.f;
  float feedback_[2] = {0.f, 0.f};
  float dc_[2] = {0.f, 0.f};  // the feedback's DC filter
  float wow_phase_ = 0.f;
  Lofi lofi_out_, lofi_feedback_;
  float wet_envelope_ = 0.f;
  float hit_ = 0.f, body_ = 0.f;  // fast and slow envelopes of the repeats

  float env_fast_ = 0.f, env_slow_ = 0.f;
  uint32_t refractory_ = 0;
  uint32_t attacks_ = 0;

  float clock_period_ = 0.f;
  uint32_t since_clock_ = 0;
  uint32_t clock_count_ = 0;
  bool clock_pending_ = false;
  float grid_phase_ = 0.f;
  uint32_t grid_beats_ = 0;

  bool frozen_ = false;
  double loop_start_ = 0.0;
  float loop_length_ = 0.f;
  float loop_phase_ = 0.f;
  float svf_state_[4][2][2] = {};  // output filter: [stage][channel][2]
  float svf_k_[4] = {1.4142f, 1.4142f, 1.4142f, 1.4142f}, svf_a1_[4] = {1.f, 1.f, 1.f, 1.f};
  float svf_a2_[4] = {}, svf_a3_[4] = {};
  float out_lp_fc_ = 20000.f, out_hp_fc_ = 20.f;
  float lim_gain_ = 1.f;  // the limiter's gain
  double scrub_back_ = 0.0;  // frozen: how far back Position has gone
  double cv_jump_ = 0.0;     // frozen: what the CV of Position adds, applied
  double cv_target_ = 0.0;   // ...and what it asks for now
  float jump_gain_ = 1.f;    // 1 (it was the dip while the CV jumped)
  double cv_from_ = 0.0;     // the place the CV came from, while it fades
  float cv_mix_ = 1.f;       // 0..1: how much of the new place sounds
  float loop_speed_ = 1.f;   // frozen: the speed the loop is playing at now
  float note_level_ = 0.f;   // the envelope of the held keys
  float drag_gain_ = 1.f;    // frozen: the loop ducks while it is dragged

  int algorithm_ = 0;
  float mix_[kNumAlgorithms] = {};          // the blend of the characters
  float pattern_mix_[kNumAlgorithms] = {};  // the blend the pattern was made with
  float density_ = 0.f;                     // of the blend
  float accident_[kNumAccidents] = {};      // of the blend
  float deep_wow_ = 0.f;  // share of the wow that comes from Degraded
  int step_ = 0;
  Step pattern_[kPatternSteps] = {};
  Step echo_pattern_[kPatternSteps] = {};  // the echo's own, one step a pass
  int echo_step_ = 0;
  EchoWear wear_[2] = {};
  float echo_pos_ = 0.f, echo_len_ = 1.f;
  bool echo_frozen_ = false, loop_wrapped_ = false;
};

/** LED colour, shared by firmware and simulator. The colour is the layer
    the pots are on, the same as on the simulator's screen: corn yellow for
    the delay, light blue for Shift. Frozen, it breathes slowly in that
    colour. It flashes on the beats of the tape delay and on attacks.
    seconds: a running clock, for the breathing. */
inline void LedColor(bool frozen, bool shift, float flash, float seconds,
                     float* r, float* g, float* b) {
  float cr = 1.f, cg = 0.72f, cb = 0.05f;   // delay: corn yellow
  if (shift) cr = 0.3f, cg = 0.75f, cb = 1.f;  // Shift: light blue
  float brightness = 0.45f;
  if (frozen) {
    // A slow breath, about every two seconds.
    const float breath = 0.5f - 0.5f * cosf(TWOPI_F * 0.5f * seconds);
    brightness = 0.12f + 0.6f * breath;
  }
  brightness += (1.f - brightness) * flash;
  *r = cr * brightness;
  *g = cg * brightness;
  *b = cb * brightness;
}

}  // namespace tapedesigner
