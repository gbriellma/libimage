// second_core.h - Lets the encoder try its two references at the same time, one in each core
#pragma once

namespace second_core {

bool begin();       // after this, lora_encode() uses core 0 too

}  // namespace second_core
