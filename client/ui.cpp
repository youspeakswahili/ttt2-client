// TTT2 Client - the look: colours, fonts and the widgets every page is made of.
#include "ui.h"
#include "platform.h"
#include "imgui_internal.h"

#include <cmath>
#include <cstdio>
#include <cctype>
#include <string>

namespace ui {

Fonts F;
SDL_Texture* g_mark = nullptr;

// ---------------------------------------------------------------- motion and shapes
float Time() { return float(ImGui::GetTime()); }
float Anim(ImGuiID id, float target, float speed)
{
    static ImGuiStorage store;
    float* v = store.GetFloatRef(id, target);
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    *v += (target - *v) * std::min(1.f, dt * speed);
    if (std::fabs(target - *v) < 0.002f) *v = target;
    return *v;
}
void Shear(ImDrawList* d, int vtxStart, float pivotY, float k)
{
    for (int i = vtxStart; i < d->VtxBuffer.Size; ++i) d->VtxBuffer[i].pos.x += (pivotY - d->VtxBuffer[i].pos.y) * k;
}
void Para(ImDrawList* d, ImVec2 a, ImVec2 b, float lean, ImU32 c)
{
    d->AddQuadFilled({ a.x + lean, a.y }, { b.x, a.y }, { b.x - lean, b.y }, { a.x, b.y }, c);
}
void ParaOutline(ImDrawList* d, ImVec2 a, ImVec2 b, float lean, ImU32 c, float thick)
{
    d->AddQuad({ a.x + lean, a.y }, { b.x, a.y }, { b.x - lean, b.y }, { a.x, b.y }, c, thick);
}
void Glow(ImDrawList* d, ImVec2 a, ImVec2 b, float lean, ImU32 c, float t)
{
    if (t <= 0.01f) return;
    for (int i = 1; i <= 6; ++i) {
        const float g = float(i) * 2.2f;
        ParaOutline(d, { a.x - g, a.y - g }, { b.x + g, b.y + g }, lean, Alpha(c, t * 0.34f / float(i)), 2.4f);
    }
}
void SlantText(ImDrawList* d, ImFont* f, float size, ImVec2 p, ImU32 c, const char* s, float k)
{
    const int v0 = d->VtxBuffer.Size;
    d->AddText(f, size, p, c, s, ImGui::FindRenderedTextEnd(s));
    Shear(d, v0, p.y + size * 0.8f, k);
}
static void ParaGrad(ImDrawList* d, ImVec2 a, ImVec2 b, float lean, ImU32 top, ImU32 bottom)
{
    const ImVec2 uv = d->_Data->TexUvWhitePixel;
    d->PrimReserve(6, 4);
    const ImDrawIdx i = ImDrawIdx(d->_VtxCurrentIdx);
    d->PrimWriteIdx(i); d->PrimWriteIdx(ImDrawIdx(i + 1)); d->PrimWriteIdx(ImDrawIdx(i + 2));
    d->PrimWriteIdx(i); d->PrimWriteIdx(ImDrawIdx(i + 2)); d->PrimWriteIdx(ImDrawIdx(i + 3));
    d->PrimWriteVtx({ a.x + lean, a.y }, uv, top);
    d->PrimWriteVtx({ b.x, a.y }, uv, top);
    d->PrimWriteVtx({ b.x - lean, b.y }, uv, bottom);
    d->PrimWriteVtx({ a.x, b.y }, uv, bottom);
}
static void Sweep(ImDrawList* d, ImVec2 a, ImVec2 b, float lean, float t)   // a light band crossing a shape
{
    const float w = b.x - a.x, x = a.x - 60 + (w + 120) * t;
    d->PushClipRect(a, b, true);
    Para(d, { x, a.y }, { x + 34, b.y }, lean + 18, IM_COL32(255, 255, 255, 34));
    Para(d, { x + 40, a.y }, { x + 48, b.y }, lean + 18, IM_COL32(255, 255, 255, 22));
    d->PopClipRect();
}

// ---------------------------------------------------------------- text
void Text(ImFont* f, float size, ImU32 c, const char* s)
{
    ImGui::PushFont(f, size);
    ImGui::PushStyleColor(ImGuiCol_Text, c);
    ImGui::TextUnformatted(s);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}
void Wrapped(ImU32 c, const char* s)
{
    ImGui::PushStyleColor(ImGuiCol_Text, c);
    ImGui::TextWrapped("%s", s);
    ImGui::PopStyleColor();
}
void Small(ImU32 c, const char* s)
{
    ImGui::PushFont(F.body, 13.f);
    Wrapped(c, s);
    ImGui::PopFont();
}
void Tag(const char* s, ImU32 c)
{
    ImGui::PushFont(F.heavy, 15.f);
    const ImVec2 sz = ImGui::CalcTextSize(s);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = sz.y + 6, w = sz.x + 26, k = 7;
    ImDrawList* d = ImGui::GetWindowDrawList();
    Para(d, p, { p.x + w, p.y + h }, k, Alpha(c, 0.18f));
    Para(d, p, { p.x + 4 + k, p.y + h }, k, c);
    SlantText(d, F.heavy, 15.f, { p.x + 14, p.y + 3 }, c, s, 0.15f);
    ImGui::Dummy({ w, h });
    ImGui::PopFont();
}
void PageHeader(const char* title, const char* subtitle)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::PushFont(F.heavy, 58.f);
    const ImVec2 ts = ImGui::CalcTextSize(title);
    ImGui::PopFont();
    // a red blade behind the first letters, the title, a rule running off to the right
    Para(d, { p.x - 6, p.y + 10 }, { p.x + 26, p.y + 58 }, 14, col::accent);
    Glow(d, { p.x - 6, p.y + 10 }, { p.x + 26, p.y + 58 }, 14, col::glow, 0.6f);
    SlantText(d, F.heavy, 58.f, { p.x + 34, p.y }, col::text, title, 0.2f);
    const float lx = p.x + 50 + ts.x, ly = p.y + 46;
    d->AddRectFilledMultiColor({ lx, ly }, { p.x + w, ly + 2 }, col::accent, Alpha(col::accent, 0.f), Alpha(col::accent, 0.f), col::accent);
    ImGui::Dummy({ w, 62 });
    if (subtitle && *subtitle) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 36);
        Text(F.body, 15.f, col::dim, subtitle);
    }
    ImGui::Dummy({ 0, 16 });
}

// ---------------------------------------------------------------- layout
// Cards: a dark glass panel with a red edge along the top, a cut corner and a slanted heading.
void BeginCard(const char* id, float height, const char* heading, const char* sub)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V(col::card));
    ImGui::PushStyleColor(ImGuiCol_Border, V(Alpha(col::line, 0.8f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 26, 22 });
    ImGui::BeginChild(id, { 0, height },
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | (height == 0 ? ImGuiChildFlags_AutoResizeY : 0));
    if (heading) {
        ImDrawList* d = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        Para(d, { p.x, p.y + 5 }, { p.x + 9, p.y + 23 }, 5, col::accent);
        std::string up(heading);
        for (char& ch : up) ch = char(std::toupper(static_cast<unsigned char>(ch)));
        SlantText(d, F.heavy, 25.f, { p.x + 18, p.y }, col::text, up.c_str(), 0.18f);
        ImGui::Dummy({ 0, 30 });
        if (sub) { Small(col::dim, sub); }
        ImGui::Dummy({ 0, 8 });
    }
}
void EndCard()
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 a = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize(), b = { a.x + sz.x, a.y + sz.y };
    d->PushClipRect(a, b, false);
    // the top edge: bright red fading out, with a short thick part at the left
    d->AddRectFilledMultiColor(a, { a.x + sz.x * 0.75f, a.y + 2 }, col::accent, Alpha(col::accent, 0.f), Alpha(col::accent, 0.f), col::accent);
    d->AddRectFilled(a, { a.x + 70, a.y + 4 }, col::glow);
    // inner shade toward the bottom
    d->AddRectFilledMultiColor({ a.x, b.y - 60 }, b, 0, 0, IM_COL32(0, 0, 0, 70), IM_COL32(0, 0, 0, 70));
    // the cut corner
    const float c = 18;
    d->AddTriangleFilled({ b.x - c, b.y }, { b.x, b.y - c }, { b.x + 1, b.y + 1 }, col::bg);
    d->AddLine({ b.x - c, b.y - 1 }, { b.x - 1, b.y - c }, Alpha(col::accent, 0.9f), 2.f);
    d->PopClipRect();
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}
void Divider()
{
    ImGui::Dummy({ 0, 6 });
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::GetWindowDrawList()->AddRectFilledMultiColor(p, { p.x + w, p.y + 1 }, col::line, Alpha(col::line, 0.f), Alpha(col::line, 0.f), col::line);
    ImGui::Dummy({ 0, 8 });
}
void Gap(float h) { ImGui::Dummy({ 0, h }); }

void RowLabel(const char* label, const char* help, float controlWidth)
{
    const float avail = ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + avail - controlWidth - 28);
    Text(F.bold, 15.f, col::text, label);
    if (help && *help) { ImGui::PushFont(F.body, 13.f); Wrapped(col::dim, help); ImGui::PopFont(); }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::SameLine(avail - controlWidth + ImGui::GetStyle().WindowPadding.x);
}

int Tabs(const char* id, int current, const char* const* labels, int count)
{
    ImGui::PushID(id);
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    for (int i = 0; i < count; ++i) {
        if (i) ImGui::SameLine(0, 6);
        ImGui::PushID(i);
        std::string up(labels[i]);
        for (char& ch : up) ch = char(std::toupper(static_cast<unsigned char>(ch)));
        ImGui::PushFont(F.heavy, 21.f);
        const ImVec2 ts = ImGui::CalcTextSize(up.c_str());
        ImGui::PopFont();
        const ImVec2 p = ImGui::GetCursorScreenPos(), size = { ts.x + 44, 40 };
        if (ImGui::InvisibleButton("tab", size)) current = i;
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        const float on = Anim(ImGui::GetItemID(), i == current ? 1.f : 0.f), h = Anim(ImGui::GetItemID() + 1, hot ? 1.f : 0.f);
        const ImVec2 b = { p.x + size.x, p.y + size.y };
        Para(d, p, b, 12, Alpha(col::cardHi, 0.9f));
        if (h > 0.01f) Para(d, p, b, 12, Alpha(col::hover, h));
        if (on > 0.01f) {
            const float x = p.x + size.x * 0.5f * (1.f - on);
            Para(d, { x, p.y }, { b.x - size.x * 0.5f * (1.f - on), b.y }, 12, col::accent);
            Glow(d, p, b, 12, col::glow, on * 0.7f);
        }
        SlantText(d, F.heavy, 21.f, { p.x + 22, p.y + 8 }, i == current || hot ? col::text : col::dim, up.c_str());
        ImGui::PopID();
    }
    const ImVec2 end = ImGui::GetCursorScreenPos();
    d->AddRectFilledMultiColor({ start.x, end.y + 4 }, { start.x + width, end.y + 5 }, col::accent, Alpha(col::accent, 0.f), Alpha(col::accent, 0.f), col::accent);
    ImGui::Dummy({ 0, 18 });
    ImGui::PopID();
    return current;
}

// ---------------------------------------------------------------- controls
bool BigButton(const char* label, ImVec2 size, bool enabled, ImU32 color)
{
    ImGui::PushID(label);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (!enabled) ImGui::BeginDisabled();
    const bool pressed = ImGui::InvisibleButton("##b", size);
    if (!enabled) ImGui::EndDisabled();
    const bool hot = enabled && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
    const bool held = ImGui::IsItemActive();
    const ImGuiID id = ImGui::GetItemID();
    const float h = Anim(id, hot ? 1.f : 0.f, 10.f);
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float k = size.y * 0.36f;
    const float push = held ? 2.f : 0.f;
    const ImVec2 a = { p.x + push, p.y + push }, b = { p.x + size.x - push, p.y + size.y - push };
    if (!enabled) {
        Para(d, a, b, k, col::cardHi);
        ParaOutline(d, a, b, k, col::line, 1.f);
    } else {
        // the blade: a dark core with the colour rising from the bottom, a hard light along the top
        const ImU32 deep = color == col::accent ? col::accentDeep : Alpha(color, 0.45f);
        Glow(d, a, b, k, color == col::accent ? col::glow : color, 0.35f + 0.65f * h);
        ParaGrad(d, a, b, k, Alpha(color, 0.6f + 0.4f * h), deep);
        Para(d, { a.x + k, a.y }, { b.x, a.y + 3 }, 1, Alpha(IM_COL32(255, 255, 255, 255), 0.35f + 0.3f * h));
        ParaOutline(d, a, b, k, Alpha(IM_COL32(255, 200, 200, 255), 0.25f + 0.5f * h), 1.5f);
        if (h > 0.02f) Sweep(d, a, b, k, std::fmod(Time() * 0.9f, 1.6f) / 1.6f);
    }
    ImGui::PushFont(F.heavy, size.y * 0.5f);
    const ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
    ImGui::PopFont();
    SlantText(d, F.heavy, size.y * 0.5f, { a.x + (size.x - ts.x) * 0.5f, a.y + (size.y - ts.y) * 0.5f }, enabled ? col::ink : col::faint, label);
    ImGui::PopID();
    return pressed && enabled;
}
bool Button(const char* label, ImVec2 size, bool enabled)
{
    ImGui::PushFont(F.bold, 14.f);
    const ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
    ImGui::PopFont();
    if (size.x <= 0) size.x = ts.x + 40;
    if (size.y <= 0) size.y = 34;
    ImGui::PushID(label);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (!enabled) ImGui::BeginDisabled();
    const bool r = ImGui::InvisibleButton("##btn", size);
    if (!enabled) ImGui::EndDisabled();
    const bool hot = enabled && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
    const float h = Anim(ImGui::GetItemID(), hot ? 1.f : 0.f);
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 b = { p.x + size.x, p.y + size.y };
    const float k = 9;
    Para(d, p, b, k, enabled ? col::cardHi : Alpha(col::cardHi, 0.5f));
    if (h > 0.01f) {
        Para(d, p, { p.x + k + (size.x - k) * h, b.y }, k, Alpha(col::accent, 0.85f * h));
        Glow(d, p, b, k, col::glow, 0.5f * h);
    }
    Para(d, p, { p.x + k + 4, b.y }, k, enabled ? col::accent : col::line);
    ParaOutline(d, p, b, k, Alpha(enabled ? col::accent : col::line, 0.5f + 0.5f * h), 1.f);
    d->AddText(F.bold, 14.f, { p.x + (size.x - ts.x) * 0.5f + 3, p.y + (size.y - ts.y) * 0.5f }, enabled ? col::text : col::faint, label,
               ImGui::FindRenderedTextEnd(label));
    ImGui::PopID();
    return r && enabled;
}
bool LinkButton(const char* label)
{
    ImGui::PushFont(F.bold, 13.f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
    const bool r = ImGui::InvisibleButton(label, ts);
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddText(p, hot ? col::blue : col::glow, label, ImGui::FindRenderedTextEnd(label));
    if (hot) d->AddLine({ p.x, p.y + ts.y }, { p.x + ts.x, p.y + ts.y }, col::blue);
    ImGui::PopFont();
    return r;
}
bool Segmented(const char* id, int* value, const char* const* labels, int count, float width)
{
    ImGui::PushID(id);
    bool changed = false;
    const float w = width > 0 ? width : ImGui::GetContentRegionAvail().x;
    const float each = (w - 4.f * float(count - 1)) / float(count);
    ImDrawList* d = ImGui::GetWindowDrawList();
    for (int i = 0; i < count; ++i) {
        if (i) ImGui::SameLine(0, 4);
        ImGui::PushID(i);
        const bool on = *value == i;
        const ImVec2 p = ImGui::GetCursorScreenPos(), b = { p.x + each, p.y + 34 };
        if (ImGui::InvisibleButton("seg", { each, 34 }) && !on) { *value = i; changed = true; }
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        const float t = Anim(ImGui::GetItemID(), on ? 1.f : 0.f), h = Anim(ImGui::GetItemID() + 7, hot ? 1.f : 0.f);
        Para(d, p, b, 8, col::cardHi);
        if (h > 0.01f) Para(d, p, b, 8, Alpha(col::hover, h));
        if (t > 0.01f) { Para(d, p, b, 8, Alpha(col::accent, t)); Glow(d, p, b, 8, col::glow, 0.4f * t); }
        ImGui::PushFont(F.bold, 13.5f);
        const ImVec2 ts = ImGui::CalcTextSize(labels[i], nullptr, true);
        ImGui::PopFont();
        d->AddText(F.bold, 13.5f, { p.x + (each - ts.x) * 0.5f, p.y + (34 - ts.y) * 0.5f }, on || hot ? col::text : col::dim, labels[i],
                   ImGui::FindRenderedTextEnd(labels[i]));
        ImGui::PopID();
    }
    ImGui::PopID();
    return changed;
}
bool Toggle(const char* id, bool* value)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = 60, h = 28;
    bool changed = false;
    if (ImGui::InvisibleButton(id, { w, h })) { *value = !*value; changed = true; }
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
    const float t = Anim(ImGui::GetItemID(), *value ? 1.f : 0.f, 16.f);
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 b = { p.x + w, p.y + h };
    Para(d, p, b, 8, hot ? col::hover : col::cardHi);
    if (t > 0.01f) { Para(d, p, b, 8, Alpha(col::accent, t)); Glow(d, p, b, 8, col::glow, 0.45f * t); }
    ParaOutline(d, p, b, 8, Alpha(col::accent, 0.6f), 1.f);
    const float kx = p.x + 4 + (w - 30) * t;
    Para(d, { kx, p.y + 4 }, { kx + 22, b.y - 4 }, 6, t > 0.5f ? col::ink : col::dim);
    return changed;
}
bool Percent(const char* id, int* value, int max, float width)
{
    // ImGui's slider does the work (mouse, keys, pad); it is drawn here as a red bar
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::SetNextItemWidth(width);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, V(0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, V(0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, V(0));
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, V(0));
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, V(0));
    ImGui::PushStyleColor(ImGuiCol_Text, V(0));
    ImGui::PushFont(F.bold, 14.f);
    const bool changed = ImGui::SliderInt(id, value, 0, max, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopFont();
    ImGui::PopStyleColor(6);
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive() || ImGui::IsItemFocused();
    const float hh = Anim(ImGui::GetItemID(), hot ? 1.f : 0.f);
    const ImVec2 sz = ImGui::GetItemRectSize();
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float tw = width - 62, cy = p.y + sz.y * 0.5f;
    const float f = max > 0 ? float(*value) / float(max) : 0.f;
    const ImVec2 a = { p.x, cy - 6 }, b = { p.x + tw, cy + 6 };
    Para(d, a, b, 6, col::cardHi);
    for (int i = 1; i < 10; ++i) d->AddLine({ a.x + tw * float(i) / 10.f, b.y - 3 }, { a.x + tw * float(i) / 10.f, b.y }, Alpha(col::line, 1.f));
    if (f > 0) {
        const ImVec2 fb = { a.x + std::max(10.f, tw * f), b.y };
        Para(d, a, fb, 6, col::accent);
        Glow(d, a, fb, 6, col::glow, 0.25f + 0.5f * hh);
    }
    const float gx = a.x + tw * f;
    Para(d, { gx - 5, cy - 12 }, { gx + 7, cy + 12 }, 5, hot ? col::ink : col::text);
    char t[16];
    std::snprintf(t, sizeof t, "%d%%", *value);
    SlantText(d, F.heavy, 22.f, { p.x + tw + 16, cy - 13 }, hot ? col::text : col::dim, t, 0.15f);
    return changed;
}
void Check(bool ok, const char* label, const char* detail)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 c = { p.x + 11, p.y + 11 };
    const ImU32 k = ok ? col::green : col::amber;
    d->AddQuadFilled({ c.x, c.y - 11 }, { c.x + 11, c.y }, { c.x, c.y + 11 }, { c.x - 11, c.y }, Alpha(k, 0.16f));
    d->AddQuad({ c.x, c.y - 11 }, { c.x + 11, c.y }, { c.x, c.y + 11 }, { c.x - 11, c.y }, Alpha(k, 0.7f), 1.2f);
    if (ok) {
        d->AddLine({ c.x - 4.5f, c.y }, { c.x - 1, c.y + 3.5f }, k, 2.2f);
        d->AddLine({ c.x - 1, c.y + 3.5f }, { c.x + 5, c.y - 3.5f }, k, 2.2f);
    } else {
        d->AddLine({ c.x, c.y - 5 }, { c.x, c.y + 1.5f }, k, 2.2f);
        d->AddCircleFilled({ c.x, c.y + 5 }, 1.4f, k);
    }
    ImGui::Dummy({ 32, 22 });
    ImGui::SameLine();
    ImGui::BeginGroup();
    Text(F.bold, 14.5f, col::text, label);
    if (detail && *detail) Small(col::dim, detail);
    ImGui::EndGroup();
    ImGui::Dummy({ 0, 4 });
}
void ConnectionBadge(int conn, int rtt)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* d = ImGui::GetWindowDrawList();
    const int filled = rtt <= 0 ? 0 : rtt <= 50 ? 4 : rtt <= 90 ? 3 : rtt <= 140 ? 2 : 1;
    const ImU32 on = filled >= 3 ? col::green : filled == 2 ? col::amber : col::red, off = col::line;
    for (int i = 0; i < 4; ++i) {
        const float h = 6.f + 4.f * float(i), x = p.x + float(i) * 6.f;
        Para(d, { x, p.y + 20.f - h }, { x + 5.f, p.y + 20.f }, 1.5f, i < filled ? on : off);
    }
    const float ix = p.x + 34.f, cy = p.y + 10.f;
    if (conn == 1) {   // wired: a plug
        d->AddRectFilled({ ix, cy - 4.f }, { ix + 16.f, cy + 5.f }, col::text, 2.f);
        for (int k = 0; k < 3; ++k) d->AddRectFilled({ ix + 3.f + 4.f * float(k), cy - 8.f }, { ix + 5.f + 4.f * float(k), cy - 4.f }, col::text);
        d->AddRectFilled({ ix + 6.f, cy + 5.f }, { ix + 10.f, cy + 10.f }, col::text);
    } else if (conn == 2) {   // Wi-Fi: arcs
        const ImVec2 c{ ix + 8.f, cy + 8.f };
        for (int k = 1; k <= 3; ++k) d->PathArcTo(c, 4.f * float(k), -2.36f, -0.79f, 12), d->PathStroke(col::text, 0, 2.f);
        d->AddCircleFilled(c, 1.8f, col::text);
    } else {
        d->AddText(F.bold, 16.f, { ix + 3.f, cy - 9.f }, col::faint, "?");
    }
    ImGui::Dummy({ 58.f, 22.f });
}
void Pill(const char* s, ImU32 c)
{
    ImGui::PushFont(F.bold, 12.f);
    const ImVec2 ts = ImGui::CalcTextSize(s);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* d = ImGui::GetWindowDrawList();
    Para(d, p, { p.x + ts.x + 22, p.y + ts.y + 8 }, 6, Alpha(c, 0.18f));
    d->AddText({ p.x + 11, p.y + 4 }, c, s);
    ImGui::Dummy({ ts.x + 22, ts.y + 8 });
    ImGui::PopFont();
}

std::string VkName(int vk)
{
    if (vk >= 'A' && vk <= 'Z') return std::string(1, char(vk));
    if (vk >= '0' && vk <= '9') return std::string(1, char(vk));
    if (vk >= 0x60 && vk <= 0x69) return "Num " + std::to_string(vk - 0x60);
    if (vk >= 0x70 && vk <= 0x87) return "F" + std::to_string(vk - 0x70 + 1);
    switch (vk) {
    case 0x04: return "Middle mouse button";
    case 0x05: return "Mouse 4 (back)";
    case 0x06: return "Mouse 5 (forward)";
    case 0x08: return "Backspace";
    case 0x09: return "Tab";
    case 0x0C: return "Clear";
    case 0x0D: return "Enter";
    case 0x13: return "Pause";
    case 0x14: return "Caps Lock";
    case 0x20: return "Space";
    case 0x21: return "Page Up";
    case 0x22: return "Page Down";
    case 0x23: return "End";
    case 0x24: return "Home";
    case 0x25: return "Left arrow";
    case 0x26: return "Up arrow";
    case 0x27: return "Right arrow";
    case 0x28: return "Down arrow";
    case 0x2D: return "Insert";
    case 0x2E: return "Delete";
    case 0x6A: return "Num *";
    case 0x6B: return "Num +";
    case 0x6D: return "Num -";
    case 0x6E: return "Num .";
    case 0x6F: return "Num /";
    case 0x90: return "Num Lock";
    case 0x91: return "Scroll Lock";
    case 0xA0: return "Left Shift";
    case 0xA1: return "Right Shift";
    case 0xA2: return "Left Ctrl";
    case 0xA3: return "Right Ctrl";
    case 0xA4: return "Left Alt";
    case 0xA5: return "Right Alt";
    default: break;
    }
    const std::string n = plat::KeyName(vk);   // the layout's own name: ; ' [ ] ö ä ...
    if (!n.empty()) return n;
    char t[16];
    std::snprintf(t, sizeof t, "Key %02X", vk);
    return t;
}

} // namespace ui
