#pragma once

// Shared by the device, music synthesizers and full-rate video audio.
#ifdef TFE_PINEDRA
#define TFE_AUDIO_RATE 48000
#else
#define TFE_AUDIO_RATE 44100
#endif
