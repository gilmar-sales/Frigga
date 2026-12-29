#include "AudioMeter.hpp"

#include "Editor/Theme/Carbon.hpp"

#include "Frigga/Audio/AudioMath.hpp"

#include <algorithm>
#include <cmath>

void AudioMeter(const char *id, AudioMeterState &state, ImVec2 size)
{
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    if(ImGui::InvisibleButton(id, size))
    {
        state.holdLeft.clipped = state.holdRight.clipped = false;
    }
    const bool clipped = state.holdLeft.clipped || state.holdRight.clipped;
    if(ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Peak %.1f dB, RMS %.1f dB%s",
                          std::max(state.holdLeft.holdDb, state.holdRight.holdDb),
                          fg::GainToDb(state.rms), clipped ? "\nClipped: click to clear" : "");
    }

    const Carbon::Tokens &t = Carbon::Color();
    ImDrawList *draw        = ImGui::GetWindowDrawList();
    const float grip        = Carbon::Px(8.0f);
    const float gap         = Carbon::Px(2.0f);
    const float width       = (size.x - gap) * 0.5f;
    const float top         = origin.y + grip;
    const float travel      = std::max(1.0f, size.y - grip * 2.0f);
    const auto yOf          = [&](float db) {
        return std::floor(top + (1.0f - editorassets::FaderPosition(db)) * travel);
    };

    const auto bar = [&](float x, float peak, const editorassets::MeterHold &hold) {
        draw->AddRectFilled(ImVec2(x, top), ImVec2(x + width, top + travel), Carbon::U32(t.field));

        // Green up to -12 dB, amber to -3, red above.
        const float db = fg::GainToDb(peak);
        const auto zone = [&](float from, float to, const ImVec4 &color) {
            if(db > from)
            {
                draw->AddRectFilled(ImVec2(x, yOf(std::min(db, to))), ImVec2(x + width, yOf(from)),
                                    Carbon::U32(color));
            }
        };
        zone(fg::kSilenceDb, -12.0f, t.supportSuccess);
        zone(-12.0f, -3.0f, t.supportWarning);
        zone(-3.0f, editorassets::kFaderMaxDb, t.supportError);

        if(hold.holdDb > fg::kSilenceDb)
        {
            const float y = yOf(hold.holdDb);
            draw->AddLine(ImVec2(x, y), ImVec2(x + width, y), Carbon::U32(t.textPrimary),
                          Carbon::Px(1.0f));
        }
        draw->AddRectFilled(ImVec2(x, origin.y), ImVec2(x + width, origin.y + grip - gap),
                            Carbon::U32(hold.clipped ? t.supportError : t.field));
    };
    bar(origin.x, state.peakLeft, state.holdLeft);
    bar(origin.x + width + gap, state.peakRight, state.holdRight);

    if(const float rms = fg::GainToDb(state.rms); rms > fg::kSilenceDb)
    {
        const float y = yOf(rms);
        draw->AddLine(ImVec2(origin.x, y), ImVec2(origin.x + size.x, y),
                      Carbon::U32(t.textSecondary), Carbon::Px(2.0f));
    }
}
