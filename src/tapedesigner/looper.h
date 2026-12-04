#pragma once
/**
 * The cassette: a snapshot of what Tapedesigner just played, which becomes
 * its input (JKO, 2026-11-12/13: "like a looped recording... it is like a
 * photo"; "the loop becomes the input, since it cuts the in. And then you can
 * reprocess it and record the buffer again": experiments like Alvin Lucier's
 * or degrading tape loops).
 *
 * Like choosing a cassette (JKO, 2026-11-13). The output is always being
 * recorded into a ring. The cassette button plays the side chosen, A or B,
 * in place of the live input: the effect processes it like any input, Wet
 * and all; on an empty side it waits, the live input going on, until REC
 * fills it. Only REC records: while playing, it
 * waits for the end of the loop and puts what the effect made of the last
 * pass in its place (another generation; the one before is lost); stopped,
 * it takes the last pulses that sounded into the side chosen. Switching
 * sides while playing plays the other one, and an empty side gets a copy of
 * the recording that was playing, like dubbing a cassette.
 *
 * It always follows the tempo, Clock or not: Beat() is called on every beat
 * of the transport, and with the transport stopped it keeps counting at the
 * last tempo it knew. The number of pulses (1, 2, 4, 8 or 16) can change
 * while it plays: more or fewer of the same recording, ending on the same
 * beat. The seam crossfades into what came just before the loop, and the
 * input fades between live and loop, so neither clicks.
 *
 * In time with the bars of the project (JKO, 2026-11-18): every pulse has
 * its number in the song (SetBeatNumber(), from Live's position), and every
 * side remembers the pulse it starts on. REC, stopped, takes the pulses that
 * end on the last bar line, so a side starts on a downbeat. The cassette
 * pressed comes in at once, at the place of the loop that belongs to that
 * moment of the bar, as if it had been playing all along; so does switching
 * sides, and a jump of the transport, while the speed is x1.
 *
 * Per block: Input() puts the loop in place of the input, then the engine
 * runs, then Record() takes the engine's output.
 */
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace tapedesigner {

constexpr int kLoopPulses[] = {1, 2, 4, 8, 16};
constexpr int kNumLoopPulses = 5;
constexpr int kMostPulses = 16;

class Looper {
 public:
  /** ring: the output, always recording. a, b: the two sides, each as long
      as the ring. */
  void Init(float sample_rate, float* ring_l, float* ring_r, float* a_l,
            float* a_r, float* b_l, float* b_r, size_t length) {
    sample_rate_ = sample_rate;
    ring_[0] = ring_l;
    ring_[1] = ring_r;
    length_ = length;
    for (size_t i = 0; i < length; i++) ring_l[i] = ring_r[i] = 0.f;
    side_[0] = Side{{a_l, a_r}, 0, 0.f, 0, 0};
    side_[1] = Side{{b_l, b_r}, 0, 0.f, 0, 0};
    written_ = 0;
    period_ = 0.5f * sample_rate;  // 120 BPM until a beat says otherwise
    since_beat_ = 0.f;
    beat_at_ = 0;
    real_beats_ = false;
    since_real_ = 0.f;
    beat_number_ = 0;
    bar_beats_ = 4;
    bar_at_ = 0;
    bar_known_ = false;
    on_ = looping_ = false;
    mix_ = 0.f;
    seam_ = static_cast<uint32_t>(0.004f * sample_rate);
    fade_step_ = 1.f / (0.008f * sample_rate);
    current_ = wanted_ = 0;
    rerecord_ = false;
    rerecord_at_ = kNever;
  }

  /** On (true) or off, how many pulses, and which side (0 A, 1 B). */
  void Set(bool on, int pulses_index, int side) {
    if (pulses_index < 0) pulses_index = 0;
    if (pulses_index >= kNumLoopPulses) pulses_index = kNumLoopPulses - 1;
    pulses_ = kLoopPulses[pulses_index];
    on_ = on;
    wanted_ = side == 1 ? 1 : 0;
  }

  /** Pitch: the cassette's playback speed, like Morphagene's Vari-Speed
      (JKO, 2026-11-13). knob -1..1: the middle stops the tape; to the right
      it runs forward, faster and faster, normal (x1, in time with Live) at
      half way and twice as fast (+12) at the end; to the left the same,
      backwards. Left anywhere, the tape keeps running at that speed. It
      glides with the motor's inertia, so a hand, an LFO, MIDI or CV moving
      it sounds like tape. */
  void SetVarispeed(float knob) {
    speed_target_ = Varispeed(knob);
  }

  /** The speed for a position of the knob: x1 is caught a little either
      way, so it can be found by hand and stays in time. */
  static float Varispeed(float knob) {
    if (knob < -1.f) knob = -1.f;
    if (knob > 1.f) knob = 1.f;
    float speed = 2.f * knob;
    if (fabsf(fabsf(speed) - 1.f) < 0.03f) speed = speed > 0.f ? 1.f : -1.f;
    return speed;
  }

  /** REC. Playing: at the end of the loop, what the effect made of the
      last pass replaces the recording (a generation). Stopped: the last
      pulses that sounded go into the side chosen, over what it held. */
  void Rec() {
    if (looping_) {
      rerecord_ = true;
    } else {
      Capture(&side_[wanted_]);
      flash_ = 0.4f * sample_rate_;  // red for a moment
      // With the cassette on, waiting on an empty side, it starts playing.
    }
  }

  /** For the cassette's colour: 0 stopped, 1 playing (orange), 2 recording
      (red). */
  int state() const {
    if (rerecord_ || rerecord_at_ != kNever || flash_ > 0.f) return 2;
    return looping_ && on_ ? 1 : 0;
  }

  /** A beat of the transport, between blocks. */
  void Beat() {
    // The tempo, from the time between two beats in a row.
    if (real_beats_ && since_real_ > 0.05f * sample_rate_ &&
        since_real_ < 4.f * sample_rate_) {
      period_ = since_real_;
    }
    real_beats_ = true;
    since_real_ = 0.f;
    since_beat_ = 0.f;
    NextBeat(written_);
  }

  /** Where the transport is: the number in the song of the last beat (0 the
      first one), when it is known for sure (between beats). A number other
      than the one counted is a jump, or the first news: the loop goes to its
      place in the bar. */
  void SetBeatNumber(int64_t number) {
    if (number == beat_number_) return;
    beat_number_ = number;
    bar_at_ = beat_at_ - static_cast<uint64_t>(Mod(number, bar_beats_) * period_);
    bar_known_ = bar_at_ <= beat_at_;
    if (speed_target_ == 1.f) Align();
  }

  /** Pulses per bar: 4 in 4/4, 3 in 3/4 or 6/8. */
  void SetBarBeats(int beats) {
    if (beats < 1) beats = 1;
    if (beats > kMostPulses) beats = kMostPulses;
    bar_beats_ = beats;
  }

  bool looping() const { return looping_; }

  /** For the screen (JKO, 2026-11-13): while the cassette plays, the side
      that sounds, whole, and where it is read. */
  struct Picture {
    const float* left;
    const float* right;
    uint64_t start, span;  // the loop, in samples of the side's buffer
    double place;          // where it is read, 0..1
    int side;              // 0 A, 1 B
  };
  bool GetPicture(Picture* out) const {
    if (!looping_ || !on_) return false;
    const uint64_t span = Span();
    if (span == 0) return false;
    const Side& side = side_[current_];
    double p = fmod(phase_, static_cast<double>(span));
    if (p < 0.0) p += static_cast<double>(span);
    *out = Picture{side.buffer[0], side.buffer[1], seam_ + side.length - span,
                   span, p / static_cast<double>(span), current_};
    return true;
  }
  float period() const { return period_; }
  float bpm() const { return 60.f * sample_rate_ / period_; }

  /** The loop in place of the input, in place, while it is on. */
  void Input(float* left, float* right, size_t size) {
    if (!looping_ && on_) Start();
    if (looping_ && wanted_ != current_) Turn();
    if (flash_ > 0.f) flash_ -= static_cast<float>(size);
    const float inertia = 1.f - expf(-1.f / (0.08f * sample_rate_));
    for (size_t i = 0; i < size; i++) {
      Count(i);
      speed_ += (speed_target_ - speed_) * inertia;
      if (on_ && looping_) {  // waiting on an empty side: still live
        mix_ = fminf(1.f, mix_ + fade_step_);
      } else if (mix_ > 0.f) {
        mix_ = fmaxf(0.f, mix_ - fade_step_);
      }
      if (!looping_) continue;
      float loop[2];
      const uint64_t span = Span();
      if (span == 0) {
        loop[0] = loop[1] = 0.f;
      } else {
        double p = fmod(phase_, static_cast<double>(span));
        if (p < 0.0) p += static_cast<double>(span);  // backwards
        // The end of a pass, when the loop comes round (either way): a
        // re-recording happens here, of a whole pass, however long the speed
        // made it.
        if (fabs(p - last_p_) > 0.5 * static_cast<double>(span)) {
          if (rerecord_ && passing_) {
            rerecord_ = false;
            rerecord_at_ = written_ + i;
            pass_length_ = written_ + i - pass_from_;
          }
          pass_from_ = written_ + i;
          passing_ = true;
        }
        last_p_ = p;
        Read(span, p, loop);
        // A tape that slows down fades out, as a head reads less the slower
        // it goes: stopped, silence.
        float level = fminf(1.f, fabsf(speed_) / 0.12f);
        level *= level;
        loop[0] *= level;
        loop[1] *= level;
      }
      phase_ += speed_;
      // An equal power fade between the live input and the loop.
      const float a = sinf(1.5707963f * mix_);
      const float b = cosf(1.5707963f * mix_);
      left[i] = b * left[i] + a * loop[0];
      right[i] = b * right[i] + a * loop[1];
      if (mix_ <= 0.f && !on_) looping_ = false;
    }
  }

  /** The output, into the ring; and the re-recording, once its pass has
      been recorded. */
  void Record(const float* left, const float* right, size_t size) {
    for (size_t i = 0; i < size; i++) {
      // The pass ended right before this sample: it is all in the ring.
      if (written_ == rerecord_at_) {
        rerecord_at_ = kNever;
        TakeAgain(size - i);
      }
      const size_t at = written_ % length_;
      ring_[0][at] = left[i];
      ring_[1][at] = right[i];
      written_++;
    }
  }

 private:
  static constexpr uint64_t kNever = ~0ull;

  struct Side {
    float* buffer[2];
    uint64_t length;  // samples of loop, after seam_ samples of lead-in
    float period;     // samples per pulse when it was recorded
    int pulses;       // 0 is empty
    int64_t first;    // the number in the song of its first pulse
  };

  static int64_t Mod(int64_t a, int64_t b) {
    const int64_t m = a % b;
    return m < 0 ? m + b : m;
  }

  /** A beat, real or not, at a place on the recording. */
  void NextBeat(uint64_t at) {
    beat_at_ = at;
    beat_number_++;
    if (Mod(beat_number_, bar_beats_) == 0) {
      bar_at_ = at;
      bar_known_ = true;
    }
  }

  /** While it plays, the loop to the place it would be at had it played
      since its first pulse. */
  void Align() {
    if (!looping_) return;
    const Side& side = side_[current_];
    const uint64_t span = Span();
    if (span == 0) return;
    const int64_t k = Mod(beat_number_ - side.first, side.pulses);
    phase_ = static_cast<double>(k) * side.period +
             static_cast<double>(static_cast<int64_t>(written_ - beat_at_));
    double p = fmod(phase_, static_cast<double>(span));
    if (p < 0.0) p += static_cast<double>(span);
    last_p_ = p;       // no false end of a pass
    passing_ = false;  // a re-recording waits for a whole pass
  }

  /** The beat grid: with the transport stopped, virtual beats at the last
      tempo, in line with the last real one. i: how far into the block, as
      the ring is only written after the engine. */
  void Count(size_t i) {
    since_beat_ += 1.f;
    since_real_ += 1.f;
    if (since_beat_ >= period_ &&
        (!real_beats_ || since_real_ > 1.5f * period_)) {
      since_beat_ -= period_;
      NextBeat(written_ + i);
    }
  }

  /** Copies from the ring, the length samples ending at end (plus the
      lead-in before them), into a side. */
  bool Take(Side* side, uint64_t end, uint64_t length) {
    const uint64_t kept = written_ < length_ ? written_ : length_;
    if (end > written_ || written_ - end + length + seam_ > kept) return false;
    const uint64_t from = end - length - seam_;
    for (uint64_t k = 0; k < length + seam_; k++) {
      const size_t at = (from + k) % length_;
      side->buffer[0][k] = ring_[0][at];
      side->buffer[1][k] = ring_[1][at];
    }
    side->length = length;
    return true;
  }

  /** The cassette pressed: it plays the side chosen, from the grid. Only
      REC records (JKO, 2026-11-13): on an empty side it waits, the live
      input going on, until REC fills it. */
  void Start() {
    current_ = wanted_;
    Side& side = side_[current_];
    if (side.pulses == 0) return;
    looping_ = true;
    rerecord_ = false;
    rerecord_at_ = kNever;
    // At once, at the place of the loop for this moment of the bar.
    Align();
  }

  /** The last whole pulses that sounded, as many as fit, up to 16, ending on
      the last bar line (on the last beat, before Live has said where the
      bars are). */
  bool Capture(Side* into) {
    Side& side = *into;
    const uint64_t end = bar_known_ ? bar_at_ : beat_at_;
    const int64_t end_number =
        bar_known_ ? beat_number_ - Mod(beat_number_, bar_beats_) : beat_number_;
    int pulses = kMostPulses;
    const uint64_t room = length_ - seam_ - 64;
    while (pulses > 1 &&
           (static_cast<uint64_t>(pulses * period_) > room ||
            !Take(&side, end, static_cast<uint64_t>(pulses * period_ + 0.5f)))) {
      pulses /= 2;
    }
    if (pulses == 1 && !Take(&side, end, static_cast<uint64_t>(period_ + 0.5f))) {
      return false;  // not even a pulse recorded yet
    }
    side.period = period_;
    side.pulses = pulses;
    side.first = end_number - pulses;
    return true;
  }

  /** Switching sides while playing: the other one, or, if it is empty, a
      copy of this one. */
  void Turn() {
    Side& from = side_[current_];
    Side& to = side_[wanted_];
    if (to.pulses == 0) {
      const uint64_t n = from.length + seam_;
      for (int c = 0; c < 2; c++) {
        std::memcpy(to.buffer[c], from.buffer[c], n * sizeof(float));
      }
      to.length = from.length;
      to.period = from.period;
      to.pulses = from.pulses;
      to.first = from.first;
    }
    current_ = wanted_;
    rerecord_ = false;
    rerecord_at_ = kNever;
    passing_ = false;
    if (speed_target_ == 1.f) Align();
  }

  /** Re-record: the pass that just ended, as the effect made it, as long
      as it took to play: at another speed the new recording keeps that
      pitch and that length, with the same number of pulses. ahead: samples
      the loop already played past the end of the pass. */
  void TakeAgain(size_t ahead) {
    Side& side = side_[current_];
    const uint64_t span = Span();
    if (span == 0) return;
    int pulses = pulses_ < side.pulses ? pulses_ : side.pulses;
    if (pulses < 1) pulses = 1;
    uint64_t length = pass_length_;
    const uint64_t room = length_ - seam_ - 64;
    if (length > room) length = room;
    if (length < 64) return;
    if (Take(&side, written_, length)) {
      side.pulses = pulses;
      side.period = static_cast<float>(length) / pulses;
      side.length = length;
      // Its first pulse: the pulses of the pass, ending on the beat nearest
      // to where it ended.
      const double beats = static_cast<double>(beat_number_) +
                           static_cast<double>(static_cast<int64_t>(written_ - beat_at_)) / period_;
      side.first = static_cast<int64_t>(llround(beats)) - pulses;
      // The new recording starts where the pass ended.
      phase_ = static_cast<double>(ahead) * speed_;
      last_p_ = 0.0;
    }
  }

  /** How long the loop plays: the pulses chosen, at most those recorded. */
  uint64_t Span() const {
    const Side& side = side_[current_];
    if (side.pulses == 0) return 0;
    int pulses = pulses_ < side.pulses ? pulses_ : side.pulses;
    uint64_t span = static_cast<uint64_t>(pulses * side.period + 0.5f);
    if (span > side.length) span = side.length;
    return span < 64 ? 0 : span;
  }

  /** A sample of the side at a position between samples. */
  float At(const Side& side, int c, double at, uint64_t start, uint64_t span) const {
    const uint64_t i = static_cast<uint64_t>(at);
    const float f = static_cast<float>(at - static_cast<double>(i));
    // Past the end of the loop it goes on from its start.
    const uint64_t j = i + 1 >= start + span ? start : i + 1;
    return side.buffer[c][i] * (1.f - f) + side.buffer[c][j] * f;
  }

  void Read(uint64_t span, double p, float* out) const {
    const Side& side = side_[current_];
    // The last span samples of the recording, after the lead-in.
    const uint64_t start = seam_ + side.length - span;
    const double at = static_cast<double>(start) + p;
    out[0] = At(side, 0, at, start, span);
    out[1] = At(side, 1, at, start, span);
    // The seam: the end of the loop fades into what came right before its
    // start, which flows into the start itself.
    if (p + seam_ >= span) {
      const float w = static_cast<float>((p + seam_ - span) / seam_);
      const double before = static_cast<double>(start) - (span - p);
      const float a = sinf(1.5707963f * w), b = cosf(1.5707963f * w);
      out[0] = b * out[0] + a * At(side, 0, before, start, span);
      out[1] = b * out[1] + a * At(side, 1, before, start, span);
    }
  }

  float sample_rate_ = 48000.f;
  float* ring_[2] = {nullptr, nullptr};
  size_t length_ = 0;
  Side side_[2] = {};
  int current_ = 0, wanted_ = 0;
  uint64_t written_ = 0;    // samples recorded so far, absolute
  float period_ = 24000.f;  // samples per beat
  float since_beat_ = 0.f;
  uint64_t beat_at_ = 0;    // where on the recording the last beat fell
  bool real_beats_ = false;
  float since_real_ = 0.f;
  int64_t beat_number_ = 0;  // the number in the song of the beat at beat_at_
  int bar_beats_ = 4;        // pulses per bar
  uint64_t bar_at_ = 0;      // where on the recording the last bar line fell
  bool bar_known_ = false;

  bool on_ = false, looping_ = false;
  int pulses_ = 4;
  float mix_ = 0.f, fade_step_ = 0.f;
  uint32_t seam_ = 192;
  double phase_ = 0.0;       // where it plays, in samples of the recording
  float speed_ = 1.f, speed_target_ = 1.f;  // Pitch, gliding
  double last_p_ = 0.0;      // the place in the loop a sample ago
  bool passing_ = false;     // a whole pass has started since playing
  uint64_t pass_from_ = 0, pass_length_ = 0;  // on the ring, the pass
  bool rerecord_ = false;
  float flash_ = 0.f;  // samples left showing red after a capture
  uint64_t rerecord_at_ = kNever;
};

}  // namespace tapedesigner
