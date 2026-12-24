// receiver.h - The board that receives: from the radio, through the decoder, to the computer
#pragma once

namespace receiver {

bool begin();
bool running();
void poll();        // decodes one frame, if it is complete, and prints it
void end();

}  // namespace receiver
