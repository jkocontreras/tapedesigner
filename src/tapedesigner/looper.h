#pragma once
/**
 * Loop: a snapshot of what Tapedesigner just played, repeated (JKO,
 * 2026-11-12: "como una grabación loopeada... es como una foto").
 *
 * The output is always being recorded into its own ring. Pressing Loop
 * repeats the last whole pulses that sounded (1, 2, 4, 8 or 16 beats of the
 * tempo), ending on the last beat before the press so the loop sits on the
 * grid, and it replaces everything: only the loop is heard, like Wet at 100 %,
 * until it is released. It always follows the tempo, Clock or not: Beat() is
 * called on every beat of the transport, and with the transport stopped it
 * keeps counting at the last tempo it knew.
 *
 * Recording stops while looping, so the snapshot stays put; changing the
 * number of pulses takes more or fewer of the same recording, still ending on
 * the same beat. The seam crossfades into what came just before the loop, and
 * Loop fades in and out, so neither clicks.
 */
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace tapedesigner {

constexpr int kLoopPulses[] = {1, 2, 4, 8, 16};
constexpr int kNumLoopPulses = 5;

class Looper {
 public:
  void Init(float sample_rate, float* left, float* right, size_t length) {
    sample_rate_ = sample_rate;
    buffer_[0] = left;
    buffer_[1] = right;
    length_ = length;
    for (size_t i = 0; i < length; i++) left[i] = right[i] = 0.f;
    written_ = 0;
    period_ = 0.5f * sample_rate;  // 120 BPM until a beat says otherwise
    since_beat_ = 0.f;
    beat_at_ = 0;
    real_beats_ = false;
    since_real_ = 0.f;
    looping_ = false;
    on_ = false;
    mix_ = 0.f;
    seam_ = static_cast<uint32_t>(0.004f * sample_rate);
    fade_step_ = 1.f / (0.008f * sample_rate);
  }

  /** On (true) or off. Takes effect at once, with a short fade. */
  void Set(bool on, int pulses_index) {
    if (pulses_index < 0) pulses_index = 0;
    if (pulses_index >= kNumLoopPulses) pulses_index = kNumLoopPulses - 1;
    pulses_ = kLoopPulses[pulses_index];
    on_ = on;
  }

  /** A beat of the transport, between Process calls. */
  void Beat() {
    // The tempo, from the time between two beats in a row.
    if (real_beats_ && since_real_ > 0.05f * sample_rate_ &&
        since_real_ < 4.f * sample_rate_) {
      period_ = since_real_;
    }
    real_beats_ = true;
    since_real_ = 0.f;
    since_beat_ = 0.f;
    beat_at_ = written_;
  }

  bool looping() const { return looping_; }
  /** Samples per beat Loop is counting with. */
  float period() const { return period_; }
  /** Beats per minute Loop is counting with. */
  float bpm() const { return 60.f * sample_rate_ / period_; }

  /** Records the output, or replaces it with the loop. In place. */
  void Process(float* left, float* right, size_t size) {
    for (size_t i = 0; i < size; i++) {
      Count();
      if (on_ && !looping_ && mix_ <= 0.f) Start();
      // Fade towards the loop when on, back to the output when off; once it
      // is all output again, recording goes on.
      if (on_) {
        mix_ = fminf(1.f, mix_ + fade_step_);
      } else if (mix_ > 0.f) {
        mix_ = fmaxf(0.f, mix_ - fade_step_);
      }
      if (looping_) {
        float loop[2];
        Read(loop);
        phase_++;
        // An equal power fade: the loop and the output are not alike.
        const float a = sinf(1.5707963f * mix_);
        const float b = cosf(1.5707963f * mix_);
        left[i] = b * left[i] + a * loop[0];
        right[i] = b * right[i] + a * loop[1];
        if (mix_ <= 0.f && !on_) looping_ = false;
      } else {
        const size_t at = written_ % length_;
        buffer_[0][at] = left[i];
        buffer_[1][at] = right[i];
        written_++;
      }
    }
  }

 private:
  /** The beat grid: with the transport stopped, virtual beats at the last
      tempo, in line with the last real one. */
  void Count() {
    since_beat_ += 1.f;
    since_real_ += 1.f;
    if (since_beat_ >= period_ &&
        (!real_beats_ || since_real_ > 1.5f * period_)) {
      since_beat_ -= period_;
      beat_at_ = written_;
    }
  }

  void Start() {
    // Ends on the last beat; as many pulses as were recorded, at most.
    end_ = beat_at_;
    loop_period_ = period_;
    looping_ = true;
    // Where in the loop it plays now: as far past a beat as the press was,
    // so the loop keeps the grid.
    phase_ = static_cast<uint64_t>(written_ - end_);
  }

  void Read(float* out) {
    // How far back from the loop's end the recording still holds, keeping
    // room for the seam.
    const uint64_t kept = written_ < length_ ? written_ : length_;
    const uint64_t since = written_ - end_;
    const uint64_t most = kept > since + 64 ? kept - since - 64 : 0;
    uint64_t pulses = static_cast<uint64_t>(pulses_);
    uint64_t span = static_cast<uint64_t>(pulses * loop_period_ + 0.5f);
    while (pulses > 1 && span + seam_ > most) {
      pulses /= 2;
      span = static_cast<uint64_t>(pulses * loop_period_ + 0.5f);
    }
    if (span < 64 || span + seam_ > most) {
      out[0] = out[1] = 0.f;
      return;
    }
    const uint64_t start = end_ - span;
    const uint64_t p = phase_ % span;
    out[0] = Sample(0, start + p);
    out[1] = Sample(1, start + p);
    // The seam: the end of the loop fades into what came right before its
    // start, which flows into the start itself.
    if (p + seam_ >= span) {
      const float w = static_cast<float>(p + seam_ - span) / seam_;
      const uint64_t before = start - (span - p);
      const float a = sinf(1.5707963f * w), b = cosf(1.5707963f * w);
      out[0] = b * out[0] + a * Sample(0, before);
      out[1] = b * out[1] + a * Sample(1, before);
    }
  }

  float Sample(int channel, uint64_t at) const {
    return buffer_[channel][at % length_];
  }

  float sample_rate_ = 48000.f;
  float* buffer_[2] = {nullptr, nullptr};
  size_t length_ = 0;
  uint64_t written_ = 0;   // samples recorded so far, absolute
  float period_ = 24000.f;  // samples per beat
  float since_beat_ = 0.f;
  uint64_t beat_at_ = 0;    // where on the recording the last beat fell
  bool real_beats_ = false;
  float since_real_ = 0.f;

  bool on_ = false, looping_ = false;
  int pulses_ = 4;
  float mix_ = 0.f, fade_step_ = 0.f;
  uint32_t seam_ = 192;
  uint64_t end_ = 0, phase_ = 0;
  float loop_period_ = 24000.f;
};

}  // namespace tapedesigner
