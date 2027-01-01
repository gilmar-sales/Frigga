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

    /// A prefab reference; empty is allowed.
    bool PrefabField(const char *label, std::string &path, AssetLibrary &library)
    {
        const auto current =
            path.ends_with(".prefab")
                ? AssetItem::File(editorassets::AssetType::Prefab, path)
                : AssetItem {};
        AssetItem picked;
        if(!library.Field(label, editorassets::MaskOf(editorassets::AssetType::Prefab), current,
                          picked))
        {
            return false;
        }
        path = picked.path;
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
    mPoint.reset();
    mDragging = false;
    mStatus   = "";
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
    const auto add = [&](fg::TerrainFoliageType type) {
        terrain.foliageTypes.push_back(std::move(type));
        mSettings.foliageType = std::uint32_t(terrain.foliageTypes.size() - 1);
        ++terrain.foliageRevision;
        mEnabled = true;
    };
    const auto number = std::to_string(terrain.foliageTypes.size() + 1);
    if(Carbon::Button("Add prefab", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
    {
        add({.name = "Foliage " + number});
    }
    ImGui::SameLine();
    if(Carbon::Button("Add grass", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
    {
        add({.name        = "Grass " + number,
             .kind        = fg::TerrainFoliageKind::Grass,
             .spacing     = 0.6f,
             .castShadows = false});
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
        ImGui::TextWrapped("Add a prefab for trees and rocks, or grass from a texture.");
        return;
    }
    mSettings.tool = TerrainTool::Foliage;
    ImGui::TextWrapped("Drag to scatter, Shift to erase. Strength is the density.");
    brushSettings();
    ImGui::SeparatorText("Type");
    auto &type  = terrain.foliageTypes[mSettings.foliageType];
    auto edited = type;
    ImGui::PushID(static_cast<int>(mSettings.foliageType));
    InputString("Name", edited.name);
    const bool grass = edited.kind == fg::TerrainFoliageKind::Grass;
    if(grass)
    {
        TextureField("Texture", edited.grass.texture, library);
        if(edited.grass.texture.empty())
        {
            ImGui::TextWrapped("Pick a texture with transparency to see the grass.");
        }
        int atlas[2] = {int(edited.grass.columns), int(edited.grass.rows)};
        if(ImGui::SliderInt2("Atlas columns, rows", atlas, 1, 8))
        {
            edited.grass.columns = std::uint32_t(std::clamp(atlas[0], 1, 8));
            edited.grass.rows    = std::uint32_t(std::clamp(atlas[1], 1, 8));
        }
        const int tiles = int(edited.grass.columns * edited.grass.rows);
        if(tiles > 1)
        {
            int tile = std::min(int(edited.grass.tile), tiles);
            if(ImGui::SliderInt("Tile", &tile, 0, tiles, tile == 0 ? "Random" : "%d"))
            {
                edited.grass.tile = std::uint32_t(tile);
            }
        }
        Carbon::Checkbox("Flip horizontally", &edited.grass.flipX);
        ImGui::SameLine();
        Carbon::Checkbox("Flip vertically", &edited.grass.flipY);
        ImGui::DragFloat("Width", &edited.grass.width, 0.02f, 0.05f, 20.0f, "%.2f m");
        ImGui::DragFloat("Height", &edited.grass.height, 0.02f, 0.05f, 20.0f, "%.2f m");
        int planes = int(edited.grass.planes);
        if(ImGui::SliderInt("Planes", &planes, 1, 4))
        {
            edited.grass.planes = std::uint32_t(planes);
        }
        ImGui::SetItemTooltip("Per tuft at Medium quality; other levels add or remove planes.");
        ImGui::SliderFloat("Offset", &edited.grass.offset, 0.0f, 1.0f, "%.2f");
        ImGui::SetItemTooltip("How far planes sit from the centre, in widths.");
        ImGui::SliderFloat("Lean", &edited.grass.lean, 0.0f, 45.0f, "%.0f deg");
        ImGui::SetItemTooltip("Largest random tilt of a plane's top towards the centre.");
        ImGui::SliderFloat("Size variation", &edited.grass.sizeVariation, 0.0f, 0.6f, "%.2f");
        if(Carbon::Checkbox("Blend base into ground", &edited.grass.matchGround) &&
           edited.grass.matchGround && !terrain.layers.empty())
        {
            edited.grass.groundColor = terrain.layers.front().tint;
        }
        if(edited.grass.matchGround)
        {
            ImGui::ColorEdit3("Ground colour", &edited.grass.groundColor.x,
                              ImGuiColorEditFlags_Float);
        }
        ImGui::SliderFloat(edited.grass.matchGround ? "Blend height" : "Base shade",
                           &edited.grass.baseFade, 0.0f, 1.0f, "%.2f");
        ImGui::ColorEdit3("Tint", &edited.grass.tint.x, ImGuiColorEditFlags_Float);
        ImGui::SliderFloat("Alpha cutoff", &edited.grass.alphaCutoff, 0.01f, 1.0f, "%.2f");
    }
    else
    {
        PrefabField("Prefab", edited.asset, library);
        if(!edited.asset.empty() && !edited.asset.ends_with(".prefab"))
        {
            ImGui::TextWrapped("Using the mesh \"%s\". Pick a prefab to replace it.",
                               edited.asset.c_str());
            Carbon::Checkbox("Cast shadows", &edited.castShadows);
        }
        else
        {
            ImGui::TextWrapped("Prefabs with colliders, scripts or lights become entities in "
                               "Play; mesh-only ones stay instanced.");
        }
    }
    ImGui::DragFloatRange2("Scale", &edited.minScale, &edited.maxScale, 0.01f, 0.01f, 50.0f);
    ImGui::DragFloat("Spacing", &edited.spacing, 0.05f, 0.1f, 100.0f, "%.2f m");
    ImGui::DragFloat("Sink", &edited.sink, 0.02f, -10.0f, 10.0f, "%.2f m");
    ImGui::DragFloatRange2("Slope", &edited.minSlope, &edited.maxSlope, 0.5f, 0.0f, 90.0f);
    Carbon::Checkbox("Align to ground", &edited.alignToNormal);
    ImGui::PopID();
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

void TerrainPanel::curvesTab(fg::TerrainComponent &terrain, AssetLibrary &library)
{
    if(Carbon::Button("Add curve", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
    {
        terrain.splines.push_back({.name   = "Curve " + std::to_string(terrain.splines.size() + 1),
                                   .pieces = {{}}});
        mSettings.spline = std::uint32_t(terrain.splines.size() - 1);
        mPoint.reset();
        ++terrain.foliageRevision;
        mEnabled = true;
    }
    for(std::uint32_t i = 0; i < terrain.splines.size(); ++i)
    {
        ImGui::PushID(int(i));
        if(ImGui::Selectable(terrain.splines[i].name.c_str(), mSettings.spline == i))
        {
            mSettings.spline = i;
            mPoint.reset();
            mEnabled = true;
        }
        ImGui::PopID();
    }
    if(mSettings.spline >= terrain.splines.size())
    {
        mSettings.tool = TerrainTool::None;
        ImGui::TextWrapped("Add a curve to build fences, walls, hedges or bridges from prefabs.");
        return;
    }
    mSettings.tool = TerrainTool::Spline;
    ImGui::TextWrapped("Click to add a point (on the line to insert one), drag to move, "
                       "Shift + click or Delete to remove.");

    auto &spline = terrain.splines[mSettings.spline];
    auto edited  = spline;
    ImGui::PushID(static_cast<int>(mSettings.spline));
    InputString("Name", edited.name);
    ImGui::Text("%zu points", edited.points.size());
    ImGui::BeginDisabled(edited.points.empty());
    if(Carbon::Button("Clear points", Carbon::ButtonKind::Ghost, 0.0f, Carbon::kSizeSm))
    {
        auto before = spline.points;
        spline.points.clear();
        edited.points.clear();
        mPoint.reset();
        ++terrain.foliageRevision;
        commitPoints(terrain, std::move(before));
    }
    ImGui::EndDisabled();
    Carbon::Checkbox("Closed", &edited.closed);
    ImGui::SameLine();
    Carbon::Checkbox("Smooth", &edited.smooth);
    int height = edited.suspended ? 1 : 0;
    if(ImGui::Combo("Height", &height, "On the ground\0Suspended (bridges)\0"))
    {
        edited.suspended = height == 1;
    }
    if(edited.suspended)
    {
        ImGui::DragFloat("Sag", &edited.sag, 0.05f, -100.0f, 100.0f, "%.2f m");
        ImGui::TextWrapped("Hangs between the ground under the first and last points. "
                           "A negative sag arches upwards.");
    }

    ImGui::SeparatorText("Pieces, in order");
    for(std::size_t i = 0; i < edited.pieces.size(); ++i)
    {
        auto &piece = edited.pieces[i];
        ImGui::PushID(int(i));
        PrefabField("Prefab", piece.prefab, library);
        int repeat = int(piece.repeat);
        if(ImGui::DragInt("Repeat", &repeat, 0.1f, 1, 1000))
        {
            piece.repeat = std::uint32_t(std::max(repeat, 1));
        }
        if(Carbon::Button("Remove piece", Carbon::ButtonKind::DangerGhost, 0.0f,
                          Carbon::kSizeSm))
        {
            edited.pieces.erase(edited.pieces.begin() + std::ptrdiff_t(i--));
        }
        ImGui::PopID();
    }
    if(Carbon::Button("Add piece", Carbon::ButtonKind::Ghost, 0.0f, Carbon::kSizeSm))
    {
        edited.pieces.emplace_back();
    }
    Carbon::Checkbox("Random order", &edited.shuffle);

    ImGui::SeparatorText("Repetition");
    int mode = int(edited.mode);
    if(ImGui::Combo("Mode", &mode, "End to end (fences)\0Fixed spacing (bushes)\0"))
    {
        edited.mode = static_cast<fg::TerrainSplineMode>(mode);
    }
    if(edited.mode == fg::TerrainSplineMode::Chain)
    {
        ImGui::DragFloat("Gap", &edited.gap, 0.01f, 0.0f, 100.0f, "%.2f m");
        Carbon::Checkbox("Stretch to fill", &edited.stretch);
        Carbon::Checkbox("Pitch with slope", &edited.followSlope);
        ImGui::PushID("post");
        PrefabField("Post", edited.post, library);
        ImGui::PopID();
        ImGui::PushID("start");
        PrefabField("Start cap", edited.startCap, library);
        ImGui::PopID();
        ImGui::PushID("end");
        PrefabField("End cap", edited.endCap, library);
        ImGui::PopID();
    }
    else
    {
        ImGui::DragFloat("Spacing", &edited.spacing, 0.05f, 0.05f, 500.0f, "%.2f m");
        Carbon::Checkbox("Space evenly", &edited.stretch);
        ImGui::DragFloat("Position jitter", &edited.jitter, 0.01f, 0.0f, 50.0f, "%.2f m");
        ImGui::DragFloat("Rotation jitter", &edited.yawJitter, 0.5f, 0.0f, 180.0f, "%.0f deg");
    }
    ImGui::DragFloat("Start margin", &edited.startMargin, 0.05f, 0.0f, 1000.0f, "%.2f m");
    ImGui::DragFloat("End margin", &edited.endMargin, 0.05f, 0.0f, 1000.0f, "%.2f m");

    ImGui::SeparatorText("Placement");
    int rows = int(edited.rows);
    if(ImGui::SliderInt("Rows", &rows, 1, 8)) edited.rows = std::uint32_t(rows);
    if(edited.rows > 1)
    {
        ImGui::DragFloat("Row spacing", &edited.rowSpacing, 0.05f, 0.05f, 100.0f, "%.2f m");
    }
    ImGui::DragFloat("Side offset", &edited.offset, 0.05f, -100.0f, 100.0f, "%.2f m");
    ImGui::DragFloat("Sink", &edited.sink, 0.02f, -10.0f, 10.0f, "%.2f m");
    ImGui::DragFloat("Piece rotation", &edited.yaw, 1.0f, -180.0f, 180.0f, "%.0f deg");
    ImGui::DragFloatRange2("Scale", &edited.minScale, &edited.maxScale, 0.01f, 0.01f, 50.0f);
    int seed = int(edited.seed);
    if(ImGui::InputInt("Seed", &seed)) edited.seed = std::uint32_t(seed);
    ImGui::PopID();

    if(edited != spline)
    {
        spline = edited;
        ++terrain.foliageRevision;
    }
    if(Carbon::Button("Remove curve", Carbon::ButtonKind::DangerGhost, 0.0f, Carbon::kSizeSm))
    {
        terrain.splines.erase(terrain.splines.begin() + mSettings.spline);
        // History entries refer to curves by index.
        mHistory.Clear();
        mSettings.spline = 0;
        mPoint.reset();
        ++terrain.foliageRevision;
    }
}

void TerrainPanel::commitPoints(const fg::TerrainComponent &terrain, std::vector<fra::Vec2> before)
{
    if(mSettings.spline >= terrain.splines.size()) return;
    const auto &points = terrain.splines[mSettings.spline].points;
    if(points == before) return;
    EditorViewport::TerrainHistory::Entry entry;
    entry.spline       = mSettings.spline;
    entry.pointsBefore = std::move(before);
    entry.pointsAfter  = points;
    mHistory.Push(std::move(entry));
}

bool TerrainPanel::splineViewport(fg::TerrainComponent &terrain, const fra::Mat4 &clip,
                                  ImVec2 start, ImVec2 size, bool canPaint)
{
    const auto &io = ImGui::GetIO();
    if(mSettings.spline >= terrain.splines.size())
    {
        mDragging = false;
        return false;
    }
    auto &spline      = terrain.splines[mSettings.spline];
    const auto project = [&](const fra::Vec3 &p) -> std::optional<ImVec2> {
        const auto v = clip * fra::Vec4(p, 1.0f);
        if(v.w <= 0) return std::nullopt;
        return ImVec2(start.x + size.x * (1 + v.x / v.w) * 0.5f,
                      start.y + size.y * (1 + v.y / v.w) * 0.5f);
    };
    auto path = fg::SampleTerrainSplinePath(terrain, spline);
    // Height of the curve over a control point; a suspended one is not on the ground.
    const auto heightAt = [&](fra::Vec2 p) {
        float height  = terrain.data.SampleHeight(p);
        float closest = FLT_MAX;
        for(const auto &v: path)
        {
            const float distance = fra::Distance(p, {v.x, v.z});
            if(spline.suspended && distance < closest)
            {
                closest = distance;
                height  = v.y;
            }
        }
        return height;
    };
    const auto screen = [&](fra::Vec2 p) { return project({p.x, heightAt(p), p.y}); };
    const auto mouse  = io.MousePos;
    const fra::Vec2 ndc(2 * (mouse.x - start.x) / size.x - 1,
                        2 * (mouse.y - start.y) / size.y - 1);
    const auto hit = EditorViewport::PickTerrain(terrain.data, clip, ndc);

    std::optional<std::size_t> hovered;
    float nearest = EditorUiScale::S(10);
    for(std::size_t i = 0; i < spline.points.size(); ++i)
    {
        if(const auto p = screen(spline.points[i]))
        {
            const float distance = std::hypot(p->x - mouse.x, p->y - mouse.y);
            if(distance < nearest)
            {
                nearest = distance;
                hovered = i;
            }
        }
    }

    const auto remove = [&](std::size_t index) {
        auto before = spline.points;
        spline.points.erase(spline.points.begin() + std::ptrdiff_t(index));
        mPoint.reset();
        ++terrain.foliageRevision;
        commitPoints(terrain, std::move(before));
    };

    bool onLine = false;
    if(mDragging)
    {
        // The ends of a suspended curve stand on the ground; the points between them move at
        // the height they were grabbed at, as there may be nothing below.
        const bool hanging = spline.suspended && mPoint && *mPoint > 0 &&
                             (spline.closed || *mPoint + 1 < spline.points.size());
        const auto target = hanging ? EditorViewport::PickHeight(clip, ndc, mDragHeight) : hit;
        const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape);
        if(cancel)
        {
            spline.points = mDragBefore;
            ++terrain.foliageRevision;
            mDragging = false;
        }
        else if(!io.MouseDown[0] || !mPoint || *mPoint >= spline.points.size())
        {
            mDragging = false;
            commitPoints(terrain, std::move(mDragBefore));
        }
        else if(target && spline.points[*mPoint] != fra::Vec2(target->x, target->z))
        {
            spline.points[*mPoint] = {target->x, target->z};
            ++terrain.foliageRevision;
        }
    }
    else
    {
        // On the line, a new point goes between its neighbours; elsewhere, at the end.
        std::size_t index  = spline.points.size();
        fra::Vec2 under    = {};
        float best         = EditorUiScale::S(8);
        std::size_t passed = 0;
        for(std::size_t i = 0; i + 1 < path.size(); ++i)
        {
            const fra::Vec2 from(path[i].x, path[i].z), to(path[i + 1].x, path[i + 1].z);
            if(passed + 1 < spline.points.size() &&
               fra::Distance(from, spline.points[passed + 1]) < 1e-3f)
            {
                ++passed;
            }
            const auto a = project(path[i]);
            const auto b = project(path[i + 1]);
            if(!a || !b) continue;
            const float dx = b->x - a->x, dy = b->y - a->y;
            const float length = dx * dx + dy * dy;
            const float t =
                length > 0.0f
                    ? std::clamp(((mouse.x - a->x) * dx + (mouse.y - a->y) * dy) / length, 0.0f,
                                 1.0f)
                    : 0.0f;
            const float distance = std::hypot(a->x + dx * t - mouse.x, a->y + dy * t - mouse.y);
            if(distance < best)
            {
                best   = distance;
                index  = passed + 1;
                under  = fra::Mix(from, to, t);
                onLine = true;
            }
        }
        // The terrain under a suspended line is far from it, or missing.
        std::optional<fra::Vec2> added;
        if(onLine && spline.suspended) added = under;
        else if(hit) added = fra::Vec2(hit->x, hit->z);

        if(canPaint && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            if(hovered && io.KeyShift)
            {
                remove(*hovered);
                hovered.reset();
            }
            else if(hovered)
            {
                mPoint      = hovered;
                mDragBefore = spline.points;
                mDragHeight = heightAt(spline.points[*hovered]);
                mDragging   = true;
            }
            else if(added)
            {
                auto before = spline.points;
                spline.points.insert(spline.points.begin() + std::ptrdiff_t(index), *added);
                mPoint = index;
                ++terrain.foliageRevision;
                commitPoints(terrain, std::move(before));
            }
        }
    }
    if(!mDragging && mPoint && *mPoint < spline.points.size() && !io.WantTextInput &&
       (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)))
    {
        remove(*mPoint);
        hovered.reset();
    }

    auto *draw       = ImGui::GetWindowDrawList();
    const auto color = Carbon::U32(Carbon::Color().interactive);
    draw->PushClipRect(start, {start.x + size.x, start.y + size.y}, true);
    // Resampled, as the points may have changed above.
    path = fg::SampleTerrainSplinePath(terrain, spline);
    for(std::size_t i = 0; i + 1 < path.size(); ++i)
    {
        const auto a = project(path[i]);
        const auto b = project(path[i + 1]);
        if(a && b) draw->AddLine(*a, *b, color, EditorUiScale::S(2));
    }
    for(std::size_t i = 0; i < spline.points.size(); ++i)
    {
        if(const auto p = screen(spline.points[i]))
        {
            const bool active = mPoint == i || hovered == i;
            draw->AddCircleFilled(*p, EditorUiScale::S(active ? 7.0f : 5.0f), color);
            draw->AddCircle(*p, EditorUiScale::S(active ? 7.0f : 5.0f),
                            IM_COL32(255, 255, 255, 255), 0, EditorUiScale::S(1.5f));
        }
    }
    draw->PopClipRect();
    return mDragging || (canPaint && (hit.has_value() || hovered.has_value() || onLine));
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
            if(mSettings.tool == TerrainTool::Paint || mSettings.tool == TerrainTool::Foliage ||
               mSettings.tool == TerrainTool::Spline)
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
        if(ImGui::BeginTabItem("Curves"))
        {
            curvesTab(terrain, library);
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
    if(mSettings.tool == TerrainTool::Spline)
    {
        return splineViewport(terrain, clip, start, size, canPaint);
    }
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
