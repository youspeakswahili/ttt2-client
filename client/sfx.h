// TTT2 Client - menu sounds: made in code when the client starts (no sound files), mixed on SDL's audio thread.
#pragma once
#include <string>

namespace sfx {
enum Kind { HOVER, SELECT, BACK, PAGE, ALERT, EIIII, CUSTOM, KIND_COUNT };
void Init();
void Shutdown();
void Play(Kind k);
void SetVolume(float v);   // 0..1 (menu sounds)
// The match-found sound: "stock" (ALERT), "eiiii" or "custom" (a WAV file the player chose); played at full volume,
// whatever the menu sounds are set to.
void PlayMatchFound(const std::string& which);
bool LoadCustom(const std::string& wavPath, std::string& error);   // into CUSTOM
} // namespace sfx
