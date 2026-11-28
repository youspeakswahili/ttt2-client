// TTT2 Client - menu sounds: made in code when the client starts (no sound files), mixed on SDL's audio thread.
#pragma once

namespace sfx {
enum Kind { HOVER, SELECT, BACK, PAGE, ALERT, KIND_COUNT };
void Init();
void Shutdown();
void Play(Kind k);
void SetVolume(float v);   // 0..1
} // namespace sfx
