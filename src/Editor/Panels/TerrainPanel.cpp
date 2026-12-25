#include "TerrainPanel.hpp"
#include "Editor/Ui/AssetLibrary.hpp"

#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/UiScale.hpp"

#include <Frigga/Asset/PrimitiveMeshFactory.hpp>

#include <cstdio>
#include <fstream>

using EditorViewport::TerrainTool;

namespace
{
    constexpr fra::FileDialogFilter kRaw[] = {
        {"RAW 16-bit little endian", "raw;r16"}
    };

    struct ToolInfo
    {
        TerrainTool tool;
        const char *name;
        const char *help;
    };

    constexpr ToolInfo kSculptTools[] = {
        {TerrainTool::Raise,     "Raise",      "Drag to raise, Shift to lower."                },
        {TerrainTool::Smooth,    "Smooth",     "Softens peaks and edges."                      },
        {TerrainTool::Flatten,   "Flatten",    "Levels to the height where the drag starts."   },
        {TerrainTool::SetHeight, "Set height", "Moves towards the height below."               },
        {TerrainTool::Ramp,      "Ramp",       "Drag from the foot to the top of a slope."     },
        {TerrainTool::Stamp,     "Stamp",      "Click to stamp a shape, Shift to carve it."    },
        {TerrainTool::Noise,     "Noise",      "Adds rough detail, Shift inverts."             },
        {TerrainTool::Terrace,   "Terrace",    "Cuts the slope into steps."                    },
        {TerrainTool::Erosion,   "Erosion",    "Rain carves gullies and deposits sediment."    },
        {TerrainTool::Thermal,   "Thermal",    "Loose material slides down steep faces."       },
        {TerrainTool::Holes,     "Holes",      "Cuts holes for caves and tunnels, Shift fills."},
    };

    bool Loadable(const std::filesystem::path &path, std::vector<std::byte> &bytes)
    {
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        // The largest RAW16 accepted: 4097 x 4097.
        if(error || size == 0 || size > 4097ull * 4097ull * 2ull)
        {
            return false;
        }
        bytes.resize(size);
        std::ifstream input(path, std::ios::binary);
        return static_cast<bool>(
            input.read(reinterpret_cast<char *>(bytes.data()), std::streamsize(size)));
    }

    bool InputString(const char *label, std::string &value)
    {
        char buffer[260]{};
        std::snprintf(buffer, sizeof(buffer), "%s", value.c_str());
        if(!ImGui::InputText(label, buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue))
        {
            return false;
        }
        value = buffer;
        return true;
    }

    void TextureField(const char *label, std::string &path, AssetLibrary &library)
    {
        const auto current =
            path.empty() ? AssetItem {}
                         : AssetItem::File(editorassets::AssetType::Texture, path);
        AssetItem picked;
        if(library.Field(label, editorassets::MaskOf(editorassets::AssetType::Texture), current,
                         picked))
        {
            path = picked.path;
        }
    }
} // namespace

void TerrainPanel::Reset()
{
    mHistory.Clear();
    mStroke.Drop();
    mStatus = "";
    mPath.clear();
    mTransfer   = Transfer::None;
    mDescLoaded = false;
    mDiscard    = mDialog.Busy();
}

void TerrainPanel::validate(const fg::TerrainComponent &terrain)
{
    if(!mStroke.Active() && mRevision != terrain.data.Revision())
    {
        mHistory.Clear();
        mDescLoaded = false;
        remember(terrain);
    }
}

void TerrainPanel::history(fg::TerrainComponent &terrain)
{
    ImGui::BeginDisabled(!mHistory.CanUndo() || mStroke.Active());
    if(Carbon::Button("Undo", Carbon::ButtonKind::Ghost, 0.0f, Carbon::kSizeSm))
    {
        mHistory.Undo(terrain);
        remember(terrain);
        mDescLoaded = false;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!mHistory.CanRedo() || mStroke.Active());
    if(Carbon::Button("Redo", Carbon::ButtonKind::Ghost, 0.0f, Carbon::kSizeSm))
    {
        mHistory.Redo(terrain);
        remember(terrain);
        mDescLoaded = false;
    }
    ImGui::EndDisabled();
}

void TerrainPanel::brushSettings()
{
    ImGui::SliderFloat("Radius", &mSettings.radius, 0.5f, 128.0f, "%.1f m",
                       ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat("Strength", &mSettings.strength, 0.01f, 1.0f, "%.2f");
    ImGui::SliderFloat("Hardness", &mSettings.hardness, 0.0f, 0.95f, "%.2f");
    int falloff = static_cast<int>(mSettings.falloff);
    if(ImGui::Combo("Falloff", &falloff, "Smooth\0Linear\0Sphere\0Tip\0"))
    {
        mSettings.falloff = static_cast<fra::TerrainFalloff>(falloff);
    }
}

void TerrainPanel::sculptTab(fra::Window *window, std::uint64_t generation)
{
    const char *help = "";
    if(ImGui::BeginTable("##tools", 3))
    {
        for(const auto &info: kSculptTools)
        {
            ImGui::TableNextColumn();
            if(ImGui::Selectable(info.name, mSettings.tool == info.tool))
            {
                mSettings.tool = info.tool;
                mEnabled       = true;
            }
        }
        ImGui::EndTable();
    }
    for(const auto &info: kSculptTools)
    {
        if(info.tool == mSettings.tool) help = info.help;
    }
    if(*help == '\0')
    {
        ImGui::TextDisabled("Pick a tool to sculpt.");
        return;
    }
    ImGui::TextWrapped("%s", help);
    brushSettings();
    switch(mSettings.tool)
    {
    case TerrainTool::SetHeight:
        ImGui::DragFloat("Height", &mSettings.height, 0.25f);
        break;
    case TerrainTool::Terrace:
        ImGui::SliderFloat("Step", &mSettings.terraceStep, 0.5f, 32.0f, "%.1f m");
        break;
    case TerrainTool::Thermal:
        ImGui::SliderFloat("Talus", &mSettings.talus, 5.0f, 70.0f, "%.0f deg");
        break;
    case TerrainTool::Noise:
        ImGui::SliderFloat("Frequency", &mSettings.noiseFrequency, 0.005f, 0.5f, "%.3f",
                           ImGuiSliderFlags_Logarithmic);
        Carbon::Checkbox("Ridged", &mSettings.noiseRidged);
        break;
    case TerrainTool::Stamp:
        if(ImGui::Combo("Shape", &mStampShape, "Cone\0Dome\0Crater\0Ridge\0Mesa\0Image\0") &&
           mStampShape < 5)
        {
            mStamp = EditorViewport::MakeTerrainStamp(mStampShape);
        }
        if(mStampShape == 5 &&
           Carbon::Button("Load RAW16 image", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
        {
            showDialog(Transfer::LoadStamp, window, generation);
        }
        ImGui::SliderFloat("Stamp height", &mSettings.stampHeight, 1.0f, 128.0f, "%.1f m");
        ImGui::SliderFloat("Rotation", &mSettings.stampRotation, 0.0f, 360.0f, "%.0f deg");
        break;
    default:
        break;
    }
}

void TerrainPanel::paintTab(fg::TerrainComponent &terrain, AssetLibrary &library)
{
    mSettings.tool = TerrainTool::Paint;
    ImGui::TextWrapped("Drag to paint the selected layer, Shift paints the first one.");
    brushSettings();
    ImGui::SeparatorText("Layers");
    mSettings.layer = std::min<std::uint32_t>(
        mSettings.layer, terrain.layers.empty() ? 0 : std::uint32_t(terrain.layers.size() - 1));
    for(std::uint32_t i = 0; i < terrain.layers.size(); ++i)
    {
        auto &layer = terrain.layers[i];
        ImGui::PushID(int(i));
        ImGui::ColorButton("##tint", {layer.tint.x, layer.tint.y, layer.tint.z, 1.0f},
                           ImGuiColorEditFlags_NoTooltip);
        ImGui::SameLine();
        if(ImGui::Selectable(layer.name.c_str(), mSettings.layer == i))
        {
            mSettings.layer = i;
            mEnabled        = true;
        }
        ImGui::PopID();
    }
    ImGui::BeginDisabled(terrain.layers.size() >= fra::kTerrainMaxLayers);
    if(Carbon::Button("Add layer", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
    {
        terrain.layers.push_back({.name = "Layer " + std::to_string(terrain.layers.size() + 1)});
        mSettings.layer = std::uint32_t(terrain.layers.size() - 1);
    }
    ImGui::EndDisabled();
    if(mSettings.layer < terrain.layers.size())
    {
        auto &layer = terrain.layers[mSettings.layer];
        ImGui::PushID("layer");
        InputString("Name", layer.name);
        TextureField("Albedo", layer.albedo, library);
        TextureField("Normal", layer.normal, library);
        TextureField("ORM", layer.orm, library);
        ImGui::ColorEdit3("Tint", &layer.tint.x, ImGuiColorEditFlags_Float);
        ImGui::DragFloat("Tile size", &layer.tileSize, 0.1f, 0.25f, 128.0f, "%.2f m");
        ImGui::SliderFloat("Roughness", &layer.roughness, 0.0f, 1.0f);
        ImGui::SliderFloat("Metalness", &layer.metalness, 0.0f, 1.0f);
        ImGui::SliderFloat("Normal strength", &layer.normalStrength, 0.0f, 2.0f);
        ImGui::SliderFloat("Height blend", &layer.heightBlend, 0.0f, 1.0f);
        Carbon::Checkbox("Triplanar (cliffs)", &layer.triplanar);
        ImGui::PopID();
    }
    if(Carbon::Button("Auto paint by height and slope", Carbon::ButtonKind::Secondary, -1.0f,
                      Carbon::kSizeSm))
    {
        // Matches the default layer order: grass, dirt, rock, sand, snow.
        const auto &desc                    = terrain.data.Desc();
        const float snow                    = desc.maxHeight * 0.25f;
        const fra::TerrainPaintRule rules[] = {
            {.layer = 3, .maxHeight = 0.5f, .blend = 2.0f},
            {.layer = 1, .minSlope = 26.0f, .blend = 6.0f},
            {.layer = 2, .minSlope = 38.0f, .blend = 6.0f},
            {.layer = 4, .minHeight = snow, .maxSlope = 45.0f, .blend = 6.0f},
        };
        run(terrain, [&](fg::TerrainComponent &t) { t.data.AutoPaint(rules); });
    }
}

void TerrainPanel::foliageTab(fg::TerrainComponent &terrain, AssetLibrary &library)
{
    ImGui::Text("%zu instances", terrain.foliage.size());
    if(Carbon::Button("Add type", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
    {
        terrain.foliageTypes.push_back(
            {.name = "Foliage " + std::to_string(terrain.foliageTypes.size() + 1)});
        mSettings.foliageType = std::uint32_t(terrain.foliageTypes.size() - 1);
        ++terrain.foliageRevision;
        mEnabled = true;
    }
    for(std::uint32_t i = 0; i < terrain.foliageTypes.size(); ++i)
    {
        ImGui::PushID(int(i));
        if(ImGui::Selectable(terrain.foliageTypes[i].name.c_str(), mSettings.foliageType == i))
        {
            mSettings.foliageType = i;
            mEnabled              = true;
        }
        ImGui::PopID();
    }
    if(mSettings.foliageType >= terrain.foliageTypes.size())
    {
        mSettings.tool = TerrainTool::None;
        ImGui::TextWrapped("Add a type to scatter trees, rocks or grass.");
        return;
    }
    mSettings.tool = TerrainTool::Foliage;
    ImGui::TextWrapped("Drag to scatter, Shift to erase. Strength is the density.");
    brushSettings();
    ImGui::SeparatorText("Type");
    auto &type  = terrain.foliageTypes[mSettings.foliageType];
    auto edited = type;
    InputString("Name", edited.name);
    fg::PrimitiveType primitive {};
    const auto mesh = fg::PrimitiveMeshFactory::TryParsePrimitive(edited.mesh, primitive)
                          ? AssetItem::Primitive(primitive)
                      : edited.mesh.empty()
                          ? AssetItem {}
                          : AssetItem::File(editorassets::AssetType::Model, edited.mesh);
    AssetItem picked;
    ImGui::PushID(static_cast<int>(mSettings.foliageType));
    if(library.Field("Mesh",
                     editorassets::MaskOf(editorassets::AssetType::Primitive) |
                         editorassets::MaskOf(editorassets::AssetType::Model),
                     mesh, picked, {.allowNone = false, .onlyStatic = true}))
    {
        edited.mesh =
            picked.type == editorassets::AssetType::Primitive ? picked.name : picked.path;
    }
    ImGui::PopID();
    ImGui::DragFloatRange2("Scale", &edited.minScale, &edited.maxScale, 0.01f, 0.01f, 50.0f);
    ImGui::DragFloat("Spacing", &edited.spacing, 0.1f, 0.2f, 100.0f, "%.1f m");
    ImGui::DragFloat("Sink", &edited.sink, 0.02f, -10.0f, 10.0f, "%.2f m");
    ImGui::DragFloatRange2("Slope", &edited.minSlope, &edited.maxSlope, 0.5f, 0.0f, 90.0f);
    Carbon::Checkbox("Align to ground", &edited.alignToNormal);
    Carbon::Checkbox("Cast shadows", &edited.castShadows);
    if(edited != type)
    {
        type = edited;
        ++terrain.foliageRevision;
    }
    if(Carbon::Button("Remove type and instances", Carbon::ButtonKind::DangerGhost, 0.0f,
                      Carbon::kSizeSm))
    {
        fg::RemoveTerrainFoliageType(terrain, mSettings.foliageType);
        // Stored instances refer to types by index.
        mHistory.Clear();
        mSettings.foliageType = 0;
    }
}

void TerrainPanel::generateTab(fg::TerrainComponent &terrain)
{
    mSettings.tool = TerrainTool::None;
    int seed       = static_cast<int>(mGenerator.noise.seed);
    if(ImGui::InputInt("Seed", &seed)) mGenerator.noise.seed = static_cast<std::uint32_t>(seed);
    int octaves = static_cast<int>(mGenerator.noise.octaves);
    if(ImGui::SliderInt("Octaves", &octaves, 1, 8))
    {
        mGenerator.noise.octaves = static_cast<std::uint32_t>(octaves);
    }
    ImGui::SliderFloat("Frequency", &mGenerator.noise.frequency, 0.001f, 0.1f, "%.4f",
                       ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat("Persistence", &mGenerator.noise.gain, 0.2f, 0.8f);
    ImGui::SliderFloat("Lacunarity", &mGenerator.noise.lacunarity, 1.5f, 3.0f);
    ImGui::SliderFloat("Warp", &mGenerator.noise.warp, 0.0f, 80.0f, "%.0f m");
    Carbon::Checkbox("Ridged mountains", &mGenerator.noise.ridged);
    ImGui::DragFloat("Base height", &mGenerator.baseHeight, 0.25f);
    ImGui::DragFloat("Amplitude", &mGenerator.amplitude, 0.5f, 0.0f, 1000.0f);
    ImGui::SliderFloat("Island", &mGenerator.island, 0.0f, 1.0f);
    ImGui::DragFloat("Terraces", &mGenerator.terrace, 0.1f, 0.0f, 64.0f, "%.1f m");
    if(Carbon::Button("Generate", Carbon::ButtonKind::Primary, -1.0f))
    {
        run(terrain, [&](fg::TerrainComponent &t) { t.data.Generate(mGenerator); });
    }
    if(Carbon::Button("Erode whole terrain", Carbon::ButtonKind::Secondary, -1.0f, Carbon::kSizeSm))
    {
        run(terrain, [&](fg::TerrainComponent &t) {
            const auto &desc = t.data.Desc();
            const fra::TerrainBrush all{.radius = desc.width + desc.depth, .hardness = 1.0f};
            const auto samples = desc.resolution * desc.resolution;
            t.data.HydraulicErosion(all, {.seed = mGenerator.noise.seed, .droplets = samples / 2});
        });
    }
    if(Carbon::Button("Reset to flat", Carbon::ButtonKind::DangerGhost, -1.0f, Carbon::kSizeSm))
    {
        run(terrain, [](fg::TerrainComponent &t) {
            t.data = fra::TerrainData(t.data.Desc());
            t.foliage.clear();
            ++t.foliageRevision;
        });
    }
}

void TerrainPanel::settingsTab(fg::TerrainComponent &terrain, fra::Window *window,
                               std::uint64_t generation)
{
    mSettings.tool = TerrainTool::None;
    if(!mDescLoaded)
    {
        mDesc       = terrain.data.Desc();
        mDescLoaded = true;
    }
    ImGui::SeparatorText("Size");
    int resolution = static_cast<int>(mDesc.resolution);
    if(ImGui::BeginCombo("Resolution", std::to_string(resolution).c_str()))
    {
        for(const int value: {129, 257, 513, 1025, 2049})
        {
            if(ImGui::Selectable(std::to_string(value).c_str(), value == resolution))
            {
                mDesc.resolution = static_cast<std::uint32_t>(value);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::DragFloat("Width", &mDesc.width, 1.0f, 8.0f, 8192.0f, "%.0f m");
    ImGui::DragFloat("Depth", &mDesc.depth, 1.0f, 8.0f, 8192.0f, "%.0f m");
    ImGui::DragFloatRange2("Heights", &mDesc.minHeight, &mDesc.maxHeight, 1.0f, -4096.0f, 4096.0f);
    const auto &current = terrain.data.Desc();
    ImGui::BeginDisabled(mDesc == current || !fra::TerrainData::IsValid(mDesc));
    if(Carbon::Button("Apply size", Carbon::ButtonKind::Secondary, -1.0f, Carbon::kSizeSm))
    {
        run(terrain, [&](fg::TerrainComponent &t) {
            t.data = t.data.Resample(mDesc);
            if(std::erase_if(t.foliage, [&](const fg::TerrainFoliageInstance &i) {
                   return !t.data.Contains({i.x, i.z});
               }) > 0)
            {
                ++t.foliageRevision;
            }
        });
    }
    ImGui::EndDisabled();

    ImGui::SeparatorText("Rendering and physics");
    Carbon::Checkbox("Cast shadows", &terrain.castShadows);
    Carbon::Checkbox("Collision", &terrain.collision);
    ImGui::SliderFloat("Anti tiling", &terrain.antiTiling, 0.0f, 1.0f);
    ImGui::SliderFloat("Color variation", &terrain.macroVariation, 0.0f, 0.6f);

    ImGui::SeparatorText("Heightmap");
    ImGui::BeginDisabled(mDialog.Busy());
    if(Carbon::Button("Import RAW16", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
    {
        showDialog(Transfer::ImportHeights, window, generation);
    }
    ImGui::SameLine();
    if(Carbon::Button("Export RAW16", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
    {
        showDialog(Transfer::ExportHeights, window, generation);
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("Square, headerless. 0 to 65535 covers the height range.");
}

void TerrainPanel::showDialog(Transfer transfer, fra::Window *window, std::uint64_t generation)
{
    mTransfer       = transfer;
    mDiscard        = false;
    const bool save = transfer == Transfer::ExportHeights;
    mDialog.Show(
        save ? fra::FileDialogKind::SaveFile : fra::FileDialogKind::OpenFile, window, kRaw,
        save ? "terrain.raw" : "", generation,
        [](void *context, const std::filesystem::path &path) {
            auto &panel = *static_cast<TerrainPanel *>(context);
            if(!panel.mDiscard) panel.mPath = path;
        },
        this);
}

void TerrainPanel::transfer(fg::TerrainComponent &terrain)
{
    if(mPath.empty()) return;
    const auto path = std::exchange(mPath, {});
    const auto kind = std::exchange(mTransfer, Transfer::None);
    if(kind == Transfer::ExportHeights)
    {
        const auto bytes = terrain.data.ExportRaw16();
        std::ofstream output(path, std::ios::binary);
        output.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
        output.close();
        mStatus = output ? "Exported RAW16." : "Could not write RAW16.";
        return;
    }

    std::vector<std::byte> bytes;
    if(!Loadable(path, bytes))
    {
        mStatus = "Could not read the file.";
        return;
    }
    if(kind == Transfer::ImportHeights)
    {
        bool imported = false;
        run(terrain, [&](fg::TerrainComponent &t) { imported = t.data.ImportRaw16(bytes); });
        mStatus = imported ? "Imported RAW16." : "Expected a square RAW16 file.";
        return;
    }
    // A stamp is the image itself, at its own resolution.
    const auto count = bytes.size() / 2;
    const auto side  = static_cast<std::uint32_t>(std::llround(std::sqrt(double(count))));
    if(side < 2 || std::size_t(side) * side * 2 != bytes.size())
    {
        mStatus = "Expected a square RAW16 file.";
        return;
    }
    mStamp = {.values = std::vector<float>(count), .side = side};
    for(std::size_t i = 0; i < count; ++i)
    {
        mStamp.values[i] = float(std::to_integer<int>(bytes[2 * i]) |
                                 (std::to_integer<int>(bytes[2 * i + 1]) << 8)) /
                           65535.0f;
    }
    mStatus = "Stamp loaded.";
}

void TerrainPanel::Draw(fg::TerrainComponent &terrain, fra::Window *window,
                        std::uint64_t generation, AssetLibrary &library)
{
    validate(terrain);
    mDialog.Poll(generation);
    transfer(terrain);

    const auto &desc = terrain.data.Desc();
    ImGui::TextDisabled("%.0f x %.0f m  /  %u x %u samples", desc.width, desc.depth,
                        desc.resolution, desc.resolution);
    history(terrain);
    ImGui::SameLine();
    Carbon::Checkbox("Brush in viewport", &mEnabled);

    if(ImGui::BeginTabBar("##terrain"))
    {
        if(ImGui::BeginTabItem("Sculpt"))
        {
            if(mSettings.tool == TerrainTool::Paint || mSettings.tool == TerrainTool::Foliage)
            {
                mSettings.tool = TerrainTool::Raise;
            }
            sculptTab(window, generation);
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Paint"))
        {
            paintTab(terrain, library);
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Foliage"))
        {
            foliageTab(terrain, library);
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Generate"))
        {
            generateTab(terrain);
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Settings"))
        {
            settingsTab(terrain, window, generation);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    if(*mStatus != '\0') ImGui::TextUnformatted(mStatus);
    ImGui::TextDisabled("[ ] radius, Shift + [ ] strength, Esc cancels,\nCtrl + click selects.");
}

bool TerrainPanel::Viewport(fg::TerrainComponent &terrain, const fra::Mat4 &world,
                            const fra::Mat4 &viewProjection, ImVec2 start, ImVec2 size,
                            bool canPaint)
{
    validate(terrain);
    const auto &io = ImGui::GetIO();
    if(mStroke.Active() && (!io.MouseDown[0] || !Sculpting()))
    {
        mStroke.End(terrain, mHistory);
        remember(terrain);
    }
    if(mStroke.Active() && ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        mStroke.Cancel(terrain);
        remember(terrain);
    }
    if(!Sculpting() || size.x <= 0.0f || size.y <= 0.0f || (!canPaint && !mStroke.Active()))
    {
        return false;
    }

    if(!io.WantTextInput)
    {
        const bool up   = ImGui::IsKeyPressed(ImGuiKey_RightBracket);
        const bool down = ImGui::IsKeyPressed(ImGuiKey_LeftBracket);
        if(up || down)
        {
            if(io.KeyShift)
            {
                mSettings.strength =
                    std::clamp(mSettings.strength + (up ? 0.05f : -0.05f), 0.01f, 1.0f);
            }
            else
            {
                mSettings.radius =
                    std::clamp(mSettings.radius * (up ? 1.15f : 1.0f / 1.15f), 0.5f, 128.0f);
            }
        }
        if(io.KeyCtrl && !mStroke.Active())
        {
            const bool redo =
                ImGui::IsKeyPressed(ImGuiKey_Y) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z));
            if(redo)
            {
                mHistory.Redo(terrain);
                remember(terrain);
            }
            else if(ImGui::IsKeyPressed(ImGuiKey_Z))
            {
                mHistory.Undo(terrain);
                remember(terrain);
            }
        }
    }
    if(io.KeyAlt || io.KeyCtrl)
    {
        return false;
    }

    const fra::Mat4 clip = viewProjection * world;
    const auto mouse     = io.MousePos;
    const auto hit       = EditorViewport::PickTerrain(
        terrain.data, clip,
        {2 * (mouse.x - start.x) / size.x - 1, 2 * (mouse.y - start.y) / size.y - 1});
    if(!hit)
    {
        return mStroke.Active();
    }
    const fra::Vec2 point(hit->x, hit->z);

    if(!mStroke.Active() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        mStroke.Begin(terrain, mSettings, point, io.KeyShift, mStamp);
    }
    if(mStroke.Active())
    {
        mStroke.Drag(terrain, point, io.DeltaTime);
        remember(terrain);
        if(mSettings.tool == TerrainTool::Ramp)
        {
            const auto screen = [&](fra::Vec2 p) -> std::optional<ImVec2> {
                const auto v = clip * fra::Vec4(p.x, terrain.data.SampleHeight(p), p.y, 1.0f);
                if(v.w <= 0) return std::nullopt;
                return ImVec2(start.x + size.x * (1 + v.x / v.w) * 0.5f,
                              start.y + size.y * (1 + v.y / v.w) * 0.5f);
            };
            const auto a = screen(mStroke.Start());
            const auto b = screen(point);
            if(a && b)
            {
                ImGui::GetWindowDrawList()->AddLine(
                    *a, *b, Carbon::U32(Carbon::Color().interactive), EditorUiScale::S(2));
            }
        }
    }

    const auto center = world * fra::Vec4(*hit, 1.0f);
    const float scale = fra::Length(fra::Vec3(world[0].x, world[0].y, world[0].z));
    terrain.cursor    = {
        .visible  = true,
        .center   = {center.x, center.y, center.z},
        .radius   = mSettings.radius * scale,
        .hardness = mSettings.hardness
    };
    return true;
}
