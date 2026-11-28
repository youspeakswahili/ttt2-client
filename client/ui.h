// TTT2 Client - the look: colours, fonts and the widgets every page is made of.
#pragma once
#include "imgui.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <string>

namespace ui {

// ---------------------------------------------------------------- colours
namespace col {
// black and deep red, with gold for highlights
inline constexpr ImU32 bg = IM_COL32(6, 4, 6, 255);
inline constexpr ImU32 side = IM_COL32(10, 6, 8, 240);
inline constexpr ImU32 card = IM_COL32(14, 9, 11, 226);
inline constexpr ImU32 cardHi = IM_COL32(32, 16, 20, 255);
inline constexpr ImU32 hover = IM_COL32(64, 18, 26, 255);
inline constexpr ImU32 line = IM_COL32(74, 26, 34, 255);
inline constexpr ImU32 text = IM_COL32(246, 240, 238, 255);
inline constexpr ImU32 dim = IM_COL32(176, 156, 158, 255);
inline constexpr ImU32 faint = IM_COL32(118, 96, 100, 255);
inline constexpr ImU32 accent = IM_COL32(222, 22, 46, 255);       // blood red
inline constexpr ImU32 accentDeep = IM_COL32(120, 6, 20, 255);
inline constexpr ImU32 glow = IM_COL32(255, 52, 70, 255);
inline constexpr ImU32 ink = IM_COL32(255, 255, 255, 255);        // text on the accent
inline constexpr ImU32 amber = IM_COL32(246, 176, 62, 255);       // needs attention
inline constexpr ImU32 red = IM_COL32(255, 88, 88, 255);
inline constexpr ImU32 green = IM_COL32(72, 222, 132, 255);
inline constexpr ImU32 blue = IM_COL32(255, 204, 110, 255);       // gold: highlights, links
} // namespace col
inline ImVec4 V(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }
inline ImU32 Alpha(ImU32 c, float a) { return (c & 0x00FFFFFF) | (ImU32(std::clamp(a, 0.f, 1.f) * 255.f) << 24); }

// ---------------------------------------------------------------- fonts (made by App::Init)
struct Fonts { ImFont* body = nullptr; ImFont* bold = nullptr; ImFont* display = nullptr; ImFont* heavy = nullptr; };
extern Fonts F;
extern SDL_Texture* g_mark;   // the client's mark (res/mark.h)

// ---------------------------------------------------------------- motion and shapes
// An eased value per id that follows target (0..1 states: hover, selected...). speed: per second.
float Anim(ImGuiID id, float target, float speed = 14.f);
float Time();
// Leans everything drawn into d since vtxStart forward (italic-style slant) around pivotY.
void Shear(ImDrawList* d, int vtxStart, float pivotY, float k = 0.22f);
// A parallelogram leaning right by lean px: the client's basic shape
void Para(ImDrawList* d, ImVec2 a, ImVec2 b, float lean, ImU32 c);
void ParaOutline(ImDrawList* d, ImVec2 a, ImVec2 b, float lean, ImU32 c, float thick = 1.5f);
// A soft red halo around a parallelogram (t = 0..1 strength)
void Glow(ImDrawList* d, ImVec2 a, ImVec2 b, float lean, ImU32 c, float t);
// Slanted heavy text drawn at p
void SlantText(ImDrawList* d, ImFont* f, float size, ImVec2 p, ImU32 c, const char* s, float k = 0.2f);

// ---------------------------------------------------------------- text
void Text(ImFont* f, float size, ImU32 c, const char* s);
void Wrapped(ImU32 c, const char* s);
void Small(ImU32 c, const char* s);                  // 13 px body text, wrapped
void Tag(const char* s, ImU32 c);                    // a slanted label: READY, IN GAME...
void PageHeader(const char* title, const char* subtitle);

// ---------------------------------------------------------------- layout
// A card: a rounded panel with an optional heading; EndCard() closes it.
void BeginCard(const char* id, float height = 0, const char* heading = nullptr, const char* sub = nullptr);
void EndCard();
void Divider();
void Gap(float h = 12);
// A setting row: label + help on the left, the control (controlWidth wide) on the right
void RowLabel(const char* label, const char* help, float controlWidth);
// Tabs along the top of a page; returns the chosen one
int Tabs(const char* id, int current, const char* const* labels, int count);

// ---------------------------------------------------------------- controls
bool BigButton(const char* label, ImVec2 size, bool enabled = true, ImU32 color = col::accent);
bool Button(const char* label, ImVec2 size = { 0, 0 }, bool enabled = true);
bool LinkButton(const char* label);
bool Segmented(const char* id, int* value, const char* const* labels, int count, float width = 0);
bool Toggle(const char* id, bool* value);            // an on/off switch
bool Percent(const char* id, int* value, int max, float width);   // a 0..max % slider; true while it changes
void Check(bool ok, const char* label, const char* detail);
void ConnectionBadge(int conn, int rtt);
void Pill(const char* s, ImU32 c);                   // a small rounded status chip

// A Windows virtual-key code as a player knows it: "Caps Lock", "Mouse 4 (back)", "F12"...
std::string VkName(int vk);

} // namespace ui
