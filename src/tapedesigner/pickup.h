#pragma once

#include <cmath>

/*
 * One pot, two parameters: the main layer and the Shift layer. When the layer
 * changes, the pot sits wherever the other parameter left it. Instead of
 * waiting for the pot to reach the stored value, the parameter answers the
 * movement right away ("value scaling"): it moves in the same direction, in
 * proportion, so pot and value reach the end of the travel together and from
 * then on they are aligned. No jump, no dead pot. Shared by the firmware and
 * the simulator.
 */
namespace tapedesigner {

class Pickup {
 public:
  void Init(float main_value, float shift_value, float pot) {
    value_[0] = main_value;
    value_[1] = shift_value;
    layer_ = 0;
    last_pot_ = pot;
  }

  /** pot: the knob's physical position, 0..1. shift: Shift active. */
  void Process(float pot, bool shift) {
    const int layer = shift ? 1 : 0;
    if (layer != layer_) {
      layer_ = layer;
      last_pot_ = pot;
      return;
    }
    const float delta = pot - last_pot_;
    // A small dead band, so the noise of a pot that is not being turned does
    // not walk the value away.
    if (std::fabs(delta) < kDeadBand) return;
    float& value = value_[layer_];
    if (delta > 0.f && last_pot_ < 1.f) {
      value += delta * (1.f - value) / (1.f - last_pot_);
    } else if (delta < 0.f && last_pot_ > 0.f) {
      value += delta * value / last_pot_;
    }
    if (std::fabs(value - pot) < kAligned) value = pot;
    if (value < 0.f) value = 0.f;
    if (value > 1.f) value = 1.f;
    last_pot_ = pot;
  }

  float main() const { return value_[0]; }
  float shift() const { return value_[1]; }
  int layer() const { return layer_; }
  /** The pot points at the value of the active layer. */
  bool aligned() const { return std::fabs(value_[layer_] - last_pot_) < kAligned; }

 private:
  static constexpr float kDeadBand = 0.002f;
  static constexpr float kAligned = 0.01f;
  float value_[2] = {0.f, 0.f};
  int layer_ = 0;
  float last_pot_ = 0.f;
};

}  // namespace tapedesigner
