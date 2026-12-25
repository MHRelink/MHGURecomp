// Android performance windows and their touch-layout handles. No game HUD coordinates or gameplay hit tests.
#pragma once
#include <algorithm>
#include <cfloat>
#include <string>
#include "imgui_internal.h"
#include "config.h"
#include "settings_panel.h"
#include "settings_locale.h"
#include "touch.h"

namespace TouchDisplays {
inline bool phone() { return ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_IsTouchScreen; }

inline constexpr const char *windows[] = {"FPS##counter", "Battery##counter", "Temperature##counter"};
inline constexpr const char *labels[] = {"FPS counter", "Battery indicator", "Temperature"};

inline ImVec2 default_pos(int id) {
    return ImVec2(10, id == TOUCH_DISPLAY_BATTERY ? 50 : id == TOUCH_DISPLAY_POWER ? 90 : 10);
}

inline ImVec2 fit(ImVec2 pos, ImVec2 size) {
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    return ImVec2(std::clamp(pos.x, 0.f, std::max(0.f, screen.x - size.x)),
                  std::clamp(pos.y, 0.f, std::max(0.f, screen.y - size.y)));
}

// Keep old forge_imgui.ini positions until a counter is explicitly placed. Never write a preview back to that file.
inline ImVec2 position(const TouchLayout &layout, int id, ImVec2 size, bool has_main) {
    const auto &p = layout.display[id];
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (p.placed) return fit(ImVec2(p.x * screen.x, p.y * screen.y), size);
    ImVec2 pos = default_pos(id);
    if (const auto *saved = ImGui::FindWindowSettingsByID(ImHashStr(windows[id])))
        pos = ImVec2(saved->Pos.x, saved->Pos.y);
    // The old 40-pixel gap puts the battery over the FPS/temperature box on high-density screens.
    if (id == TOUCH_DISPLAY_BATTERY && has_main && pos.x == 10 && pos.y == 50)
        pos = ImVec2(10 + 23 * ImGui::GetFontSize(), 10);
    return fit(pos, size);
}

inline bool begin(int id, bool has_main = false) {
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (phone()) {
        const auto *win = ImGui::FindWindowByName(windows[id]);
        ImGui::SetNextWindowPos(position(*touch_layout_current(), id, win ? win->Size : ImVec2(), has_main));
        flags |= ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs;
    } else {
        ImGui::SetNextWindowPos(default_pos(id), ImGuiCond_FirstUseEver);
    }
    ImGui::SetNextWindowBgAlpha(0.6f);
    return ImGui::Begin(windows[id], nullptr, flags);
}

struct Frames {
    struct Frame { ImRect rect; std::string label; } boxes[TOUCH_DISPLAY_COUNT];
    const float fs = ImGui::GetFontSize() * 1.35f;

    explicit Frames(const TouchLayout &layout) {
        if (!phone()) return;
        const SettingsCounters c = settings_panel_counters();
        const int lang = settings_panel_language();
        auto add = [&](int id) {
            auto &box = boxes[id];
            auto append = [&](int key) {
                if (!box.label.empty()) box.label += " / ";
                box.label += settings_text(lang, labels[key]);
            };
            append(id);
            if (id == TOUCH_DISPLAY_FPS) {
                if (c.battery == BATTERY_WITH_FPS) append(TOUCH_DISPLAY_BATTERY);
                if (c.power == POWER_WITH_FPS) append(TOUCH_DISPLAY_POWER);
                if (c.temperature != TEMP_OFF) append(TOUCH_DISPLAY_TEMP);
            }
            const float width = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, box.label.c_str()).x;
            ImVec2 size(width + 2.8f * fs, std::max(44.f, fs * 2.6f));
            const ImGuiWindow *win = ImGui::FindWindowByName(windows[id]);
            if (win) size = ImMax(size, win->Size);
            ImVec2 pos = position(layout, id, size, c.fps || c.temperature != TEMP_OFF);
            box.rect = ImRect(pos, ImVec2(pos.x + size.x, pos.y + size.y));
        };
        if (c.fps) add(TOUCH_DISPLAY_FPS);
        else if (c.temperature != TEMP_OFF) add(TOUCH_DISPLAY_TEMP);
        if (c.battery == BATTERY_ALONE) add(TOUCH_DISPLAY_BATTERY);
        if (c.power == POWER_ALONE) add(TOUCH_DISPLAY_POWER);
    }

    int hit(ImVec2 point) const {
        for (int i = TOUCH_DISPLAY_COUNT - 1; i >= 0; --i)
            if (!boxes[i].label.empty() && boxes[i].rect.Contains(point)) return i;
        return -1;
    }

    void move(TouchLayout &layout, int id, ImVec2 pos) {
        auto &rect = boxes[id].rect;
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        pos = fit(pos, rect.GetSize());
        rect.Translate(ImVec2(pos.x - rect.Min.x, pos.y - rect.Min.y));
        layout.display[id] = {pos.x / screen.x, pos.y / screen.y, true};
    }

    void draw(ImDrawList *dl, int selected) const {
        for (int i = 0; i < TOUCH_DISPLAY_COUNT; ++i) {
            const auto &box = boxes[i];
            if (box.label.empty()) continue;
            const ImRect &r = box.rect;
            const ImU32 ink = i == selected ? IM_COL32(255, 221, 115, 255) : IM_COL32(238, 198, 112, 255);
            dl->AddRectFilled(r.Min, r.Max, i == selected ? IM_COL32(82, 60, 27, 245) : IM_COL32(29, 22, 15, 232), fs * .55f);
            dl->AddRect(r.Min, r.Max, ink, fs * .55f, std::max(2.f, fs * .10f));
            const float y = r.GetCenter().y;
            for (int j = 0; j < 6; ++j)
                dl->AddCircleFilled(ImVec2(r.Min.x + fs * (.8f + .42f * (j % 2)), y + fs * .44f * (j / 2 - 1)), fs * .115f, ink);
            dl->AddText(ImGui::GetFont(), fs, ImVec2(r.Min.x + fs * 1.95f, y - fs * .5f),
                        IM_COL32(255, 241, 209, 255), box.label.c_str());
        }
    }
};
}  // namespace TouchDisplays
