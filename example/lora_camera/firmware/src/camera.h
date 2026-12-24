// camera.h - The board that sends: frames from the computer, through the encoder, to the radio
#pragma once

namespace camera {

constexpr int WIDTH = 128, HEIGHT = 128;

// Works until the computer sends an empty frame or stops, or the other board does not answer.
void run(float budget, float target, float floor);

}  // namespace camera
