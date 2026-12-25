#include "ThumbnailImage.hpp"

#include <assimp/Importer.hpp>
#include <assimp/GltfMaterial.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

// A private copy of the decoder (STB_IMAGE_STATIC): Freya does not export its own.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <Freya/Vendor/stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <set>
#include <system_error>

namespace editorassets
{
    namespace
    {
        /// Larger sources keep the type icon instead of stalling the worker.
        constexpr std::uintmax_t kMaxSourceBytes = 256u * 1024u * 1024u;
        constexpr std::uint32_t kMaxTriangles    = 2'000'000;

        struct Image
        {
            int width  = 0;
            int height = 0;
            std::unique_ptr<stbi_uc, void (*)(void *)> pixels {nullptr, stbi_image_free};

            explicit operator bool() const { return pixels != nullptr && width > 0 && height > 0; }
        };

        Image DecodeFile(const std::filesystem::path &file)
        {
            std::error_code ec;
            if(std::filesystem::file_size(file, ec) > kMaxSourceBytes || ec)
            {
                return {};
            }
            Image image;
            int channels = 0;
            image.pixels.reset(
                stbi_load(file.string().c_str(), &image.width, &image.height, &channels, 4));
            return image;
        }

        /// Box filter from a @p width x @p height RGBA image to outW x outH.
        std::vector<std::uint8_t> Downscale(const std::uint8_t *source, int width, int height,
                                            int outW, int outH)
        {
            std::vector<std::uint8_t> out(static_cast<std::size_t>(outW) * outH * 4);
            for(int y = 0; y < outH; ++y)
            {
                const int y0 = y * height / outH;
                const int y1 = std::max(y0 + 1, (y + 1) * height / outH);
                for(int x = 0; x < outW; ++x)
                {
                    const int x0 = x * width / outW;
                    const int x1 = std::max(x0 + 1, (x + 1) * width / outW);
                    // Colors are weighted by alpha so transparent texels do not bleed in.
                    std::array<std::uint64_t, 3> color {};
                    std::uint64_t alpha = 0;
                    for(int sy = y0; sy < y1; ++sy)
                    {
                        for(int sx = x0; sx < x1; ++sx)
                        {
                            const auto *p = source + (static_cast<std::size_t>(sy) * width + sx) * 4;
                            for(int c = 0; c < 3; ++c)
                            {
                                color[c] += static_cast<std::uint64_t>(p[c]) * p[3];
                            }
                            alpha += p[3];
                        }
                    }
                    auto *to = out.data() + (static_cast<std::size_t>(y) * outW + x) * 4;
                    for(int c = 0; c < 3; ++c)
                    {
                        to[c] = static_cast<std::uint8_t>(alpha ? color[c] / alpha : 0);
                    }
                    to[3] = static_cast<std::uint8_t>(
                        alpha / (static_cast<std::uint64_t>(y1 - y0) * (x1 - x0)));
                }
            }
            return out;
        }

        struct Vertex
        {
            aiVector3D position;
            float u = 0.0f;
            float v = 0.0f;
        };

        struct Surface
        {
            aiColor4D color {0.75f, 0.75f, 0.78f, 1.0f};
            Image texture;
        };

        struct Triangle
        {
            std::array<Vertex, 3> corners;
            std::size_t surface = 0;
        };

        Surface ReadSurface(const aiScene &scene, const aiMaterial &material,
                            const std::filesystem::path &modelFile)
        {
            Surface surface;
            aiColor4D color;
            if(material.Get(AI_MATKEY_BASE_COLOR, color) == AI_SUCCESS ||
               material.Get(AI_MATKEY_COLOR_DIFFUSE, color) == AI_SUCCESS)
            {
                surface.color = color;
            }

            aiString path;
            if(material.GetTexture(aiTextureType_BASE_COLOR, 0, &path) != AI_SUCCESS &&
               material.GetTexture(aiTextureType_DIFFUSE, 0, &path) != AI_SUCCESS)
            {
                return surface;
            }
            if(const auto *embedded = scene.GetEmbeddedTexture(path.C_Str()))
            {
                // mHeight == 0 means an encoded file of mWidth bytes.
                if(embedded->mHeight == 0)
                {
                    int channels = 0;
                    surface.texture.pixels.reset(stbi_load_from_memory(
                        reinterpret_cast<const stbi_uc *>(embedded->pcData),
                        static_cast<int>(embedded->mWidth), &surface.texture.width,
                        &surface.texture.height, &channels, 4));
                }
            }
            else
            {
                std::string relative = path.C_Str();
                std::ranges::replace(relative, '\\', '/');
                surface.texture = DecodeFile(modelFile.parent_path() / relative);
            }
            return surface;
        }

        void CollectTriangles(const aiScene &scene, const aiNode &node,
                              const aiMatrix4x4 &parent, bool skinKeepsMeshSpace,
                              std::vector<Triangle> &out)
        {
            const aiMatrix4x4 world = parent * node.mTransformation;
            for(unsigned m = 0; m < node.mNumMeshes; ++m)
            {
                const aiMesh &mesh = *scene.mMeshes[node.mMeshes[m]];
                // glTF skins are authored in model space: the node transform does not apply.
                const bool raw     = skinKeepsMeshSpace && mesh.HasBones();
                const auto corner  = [&](unsigned index) {
                    Vertex vertex {.position = raw ? mesh.mVertices[index]
                                                   : world * mesh.mVertices[index]};
                    if(mesh.HasTextureCoords(0))
                    {
                        vertex.u = mesh.mTextureCoords[0][index].x;
                        vertex.v = mesh.mTextureCoords[0][index].y;
                    }
                    return vertex;
                };
                for(unsigned f = 0; f < mesh.mNumFaces && out.size() < kMaxTriangles; ++f)
                {
                    const aiFace &face = mesh.mFaces[f];
                    if(face.mNumIndices != 3)
                    {
                        continue;
                    }
                    out.push_back({{corner(face.mIndices[0]), corner(face.mIndices[1]),
                                    corner(face.mIndices[2])},
                                   mesh.mMaterialIndex});
                }
            }
            for(unsigned i = 0; i < node.mNumChildren; ++i)
            {
                CollectTriangles(scene, *node.mChildren[i], world, skinKeepsMeshSpace, out);
            }
        }

        /// Orthographic, flat shaded rasterization at twice the size, then downscaled.
        std::vector<std::uint8_t> Rasterize(std::vector<Triangle> &triangles,
                                            const std::vector<Surface> &surfaces)
        {
            constexpr int size = static_cast<int>(kThumbnailSize) * 2;
            aiMatrix4x4 yaw;
            aiMatrix4x4 pitch;
            aiMatrix4x4::RotationY(-0.6f, yaw);
            aiMatrix4x4::RotationX(0.38f, pitch);
            const aiMatrix4x4 view = pitch * yaw;

            aiVector3D low(std::numeric_limits<float>::max());
            aiVector3D high(std::numeric_limits<float>::lowest());
            for(auto &triangle: triangles)
            {
                for(auto &corner: triangle.corners)
                {
                    corner.position = view * corner.position;
                    low.x           = std::min(low.x, corner.position.x);
                    low.y           = std::min(low.y, corner.position.y);
                    high.x          = std::max(high.x, corner.position.x);
                    high.y          = std::max(high.y, corner.position.y);
                }
            }
            const float extent = std::max({high.x - low.x, high.y - low.y, 1e-6f});
            const float scale  = static_cast<float>(size) * 0.9f / extent;
            const float centerX = (low.x + high.x) * 0.5f;
            const float centerY = (low.y + high.y) * 0.5f;

            std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * size * 4, 0);
            std::vector<float> depth(static_cast<std::size_t>(size) * size,
                                     std::numeric_limits<float>::lowest());
            aiVector3D light(0.4f, 0.6f, 0.7f);
            light.Normalize();

            for(const auto &triangle: triangles)
            {
                const auto &[a, b, c] = triangle.corners;
                aiVector3D normal     = (b.position - a.position) ^ (c.position - a.position);
                if(normal.SquareLength() <= 0.0f)
                {
                    continue;
                }
                normal.Normalize();
                // Both sides are lit, so inverted winding does not leave holes.
                if(normal.z < 0.0f)
                {
                    normal = -normal;
                }
                const float shade = 0.3f + 0.7f * std::max(0.0f, normal * light);

                std::array<float, 3> x {};
                std::array<float, 3> y {};
                for(int i = 0; i < 3; ++i)
                {
                    const auto &p = triangle.corners[i].position;
                    x[i]          = (p.x - centerX) * scale + size * 0.5f;
                    y[i]          = size * 0.5f - (p.y - centerY) * scale;
                }
                const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
                if(std::abs(area) < 1e-8f)
                {
                    continue;
                }
                const int minX = std::max(0, static_cast<int>(std::min({x[0], x[1], x[2]})));
                const int maxX = std::min(size - 1, static_cast<int>(std::max({x[0], x[1], x[2]})));
                const int minY = std::max(0, static_cast<int>(std::min({y[0], y[1], y[2]})));
                const int maxY = std::min(size - 1, static_cast<int>(std::max({y[0], y[1], y[2]})));
                const Surface &surface = surfaces[triangle.surface];

                for(int py = minY; py <= maxY; ++py)
                {
                    for(int px = minX; px <= maxX; ++px)
                    {
                        const float sx = px + 0.5f;
                        const float sy = py + 0.5f;
                        const float wa =
                            ((x[1] - sx) * (y[2] - sy) - (x[2] - sx) * (y[1] - sy)) / area;
                        const float wb =
                            ((x[2] - sx) * (y[0] - sy) - (x[0] - sx) * (y[2] - sy)) / area;
                        const float wc = 1.0f - wa - wb;
                        if(wa < 0.0f || wb < 0.0f || wc < 0.0f)
                        {
                            continue;
                        }
                        const float z = wa * a.position.z + wb * b.position.z + wc * c.position.z;
                        const auto at = static_cast<std::size_t>(py) * size + px;
                        if(z <= depth[at])
                        {
                            continue;
                        }

                        std::array<float, 3> color {surface.color.r, surface.color.g,
                                                    surface.color.b};
                        if(surface.texture)
                        {
                            const float u = wa * a.u + wb * b.u + wc * c.u;
                            // Assimp keeps V up; images are stored top row first.
                            const float v = 1.0f - (wa * a.v + wb * b.v + wc * c.v);
                            const int tx  = std::min(
                                surface.texture.width - 1,
                                static_cast<int>((u - std::floor(u)) * surface.texture.width));
                            const int ty = std::min(
                                surface.texture.height - 1,
                                static_cast<int>((v - std::floor(v)) * surface.texture.height));
                            const auto *texel =
                                surface.texture.pixels.get() +
                                (static_cast<std::size_t>(ty) * surface.texture.width + tx) * 4;
                            for(int i = 0; i < 3; ++i)
                            {
                                color[i] *= texel[i] / 255.0f;
                            }
                        }
                        depth[at] = z;
                        for(int i = 0; i < 3; ++i)
                        {
                            pixels[at * 4 + i] = static_cast<std::uint8_t>(
                                std::clamp(color[i] * shade, 0.0f, 1.0f) * 255.0f);
                        }
                        pixels[at * 4 + 3] = 255;
                    }
                }
            }
            return Downscale(pixels.data(), size, size, kThumbnailSize, kThumbnailSize);
        }

        constexpr std::array<char, 4> kMagic {'F', 'G', 'T', '1'};
        constexpr std::uint32_t kMaxClips      = 1024;
        constexpr std::uint32_t kMaxClipLength = 1024;

        template <class T> void Write(std::ostream &out, const T &value)
        {
            out.write(reinterpret_cast<const char *>(&value), sizeof(value));
        }

        template <class T> bool Read(std::istream &in, T &value)
        {
            return static_cast<bool>(in.read(reinterpret_cast<char *>(&value), sizeof(value)));
        }
    } // namespace

    std::optional<Thumbnail> MakeImageThumbnail(const std::filesystem::path &file)
    {
        const Image image = DecodeFile(file);
        if(!image)
        {
            return std::nullopt;
        }
        const int largest = std::max(image.width, image.height);
        const int limit   = std::min<int>(largest, kThumbnailSize);
        const int width   = std::max(1, image.width * limit / largest);
        const int height  = std::max(1, image.height * limit / largest);

        Thumbnail thumbnail;
        thumbnail.width       = static_cast<std::uint32_t>(width);
        thumbnail.height      = static_cast<std::uint32_t>(height);
        thumbnail.rgba        = Downscale(image.pixels.get(), image.width, image.height, width,
                                          height);
        thumbnail.info.width  = static_cast<std::uint32_t>(image.width);
        thumbnail.info.height = static_cast<std::uint32_t>(image.height);
        return thumbnail;
    }

    std::optional<Thumbnail> MakeModelThumbnail(const std::filesystem::path &file)
    {
        std::error_code ec;
        if(std::filesystem::file_size(file, ec) > kMaxSourceBytes || ec)
        {
            return std::nullopt;
        }
        Assimp::Importer importer;
        const aiScene *scene = importer.ReadFile(
            file.string(), aiProcess_Triangulate | aiProcess_SortByPType);
        if(scene == nullptr || scene->mRootNode == nullptr || scene->mNumMeshes == 0)
        {
            return std::nullopt;
        }

        Thumbnail thumbnail;
        auto &info     = thumbnail.info;
        info.meshes    = scene->mNumMeshes;
        info.materials = scene->mNumMaterials;
        std::set<std::string> joints;
        for(unsigned m = 0; m < scene->mNumMeshes; ++m)
        {
            const aiMesh &mesh = *scene->mMeshes[m];
            info.triangles += mesh.mNumFaces;
            for(unsigned b = 0; b < mesh.mNumBones; ++b)
            {
                joints.insert(mesh.mBones[b]->mName.C_Str());
            }
        }
        info.joints = static_cast<std::uint32_t>(joints.size());
        for(unsigned a = 0; a < scene->mNumAnimations && a < kMaxClips; ++a)
        {
            info.clips.emplace_back(scene->mAnimations[a]->mName.C_Str());
        }

        auto extension = file.extension().string();
        std::ranges::transform(extension, extension.begin(), [](unsigned char ch) {
            return static_cast<char>(std::tolower(ch));
        });
        std::vector<Triangle> triangles;
        CollectTriangles(*scene, *scene->mRootNode, aiMatrix4x4 {},
                         extension == ".gltf" || extension == ".glb", triangles);
        if(!triangles.empty())
        {
            std::vector<Surface> surfaces;
            surfaces.reserve(scene->mNumMaterials);
            for(unsigned i = 0; i < scene->mNumMaterials; ++i)
            {
                surfaces.push_back(ReadSurface(*scene, *scene->mMaterials[i], file));
            }
            thumbnail.width  = kThumbnailSize;
            thumbnail.height = kThumbnailSize;
            thumbnail.rgba   = Rasterize(triangles, surfaces);
        }
        return thumbnail;
    }

    Thumbnail MakeWaveformThumbnail(std::span<const float> peaks, float durationSec)
    {
        Thumbnail thumbnail;
        thumbnail.info.durationSec = durationSec;
        if(peaks.empty())
        {
            return thumbnail;
        }
        constexpr int size = static_cast<int>(kThumbnailSize);
        thumbnail.width    = kThumbnailSize;
        thumbnail.height   = kThumbnailSize;
        thumbnail.rgba.assign(static_cast<std::size_t>(size) * size * 4, 0);
        for(int x = 0; x < size; ++x)
        {
            const auto begin = static_cast<std::size_t>(x) * peaks.size() / size;
            const auto end   = std::max(begin + 1, static_cast<std::size_t>(x + 1) * peaks.size() / size);
            float peak       = 0.0f;
            for(auto i = begin; i < end && i < peaks.size(); ++i)
            {
                peak = std::max(peak, std::abs(peaks[i]));
            }
            const int half = std::max(1, static_cast<int>(std::min(peak, 1.0f) * size * 0.45f));
            for(int y = size / 2 - half; y < size / 2 + half; ++y)
            {
                auto *p = thumbnail.rgba.data() + (static_cast<std::size_t>(y) * size + x) * 4;
                p[0]    = 120;
                p[1]    = 200;
                p[2]    = 230;
                p[3]    = 255;
            }
        }
        return thumbnail;
    }

    std::string ThumbnailCacheName(const std::string &assetPath, std::uintmax_t size,
                                   std::int64_t modified)
    {
        // FNV-1a: std::hash is not stable between builds.
        std::uint64_t hash = 0xcbf29ce484222325ull;
        for(const unsigned char ch: assetPath)
        {
            hash = (hash ^ ch) * 0x100000001b3ull;
        }
        return std::format("{:016x}-{:x}-{:x}.thumb", hash, size,
                           static_cast<std::uint64_t>(modified));
    }

    bool SaveThumbnail(const std::filesystem::path &file, const Thumbnail &thumbnail)
    {
        std::error_code ec;
        std::filesystem::create_directories(file.parent_path(), ec);
        auto temporary = file;
        temporary += ".tmp";
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            out.write(kMagic.data(), kMagic.size());
            const auto &info = thumbnail.info;
            for(const auto value: {thumbnail.width, thumbnail.height, info.width, info.height,
                                   info.meshes, info.triangles, info.materials, info.joints})
            {
                Write(out, value);
            }
            Write(out, info.durationSec);
            Write(out, static_cast<std::uint32_t>(std::min<std::size_t>(info.clips.size(),
                                                                        kMaxClips)));
            for(std::size_t i = 0; i < info.clips.size() && i < kMaxClips; ++i)
            {
                const auto length = static_cast<std::uint32_t>(
                    std::min<std::size_t>(info.clips[i].size(), kMaxClipLength));
                Write(out, length);
                out.write(info.clips[i].data(), length);
            }
            out.write(reinterpret_cast<const char *>(thumbnail.rgba.data()),
                      static_cast<std::streamsize>(thumbnail.rgba.size()));
            if(!out)
            {
                return false;
            }
        }
        std::filesystem::rename(temporary, file, ec);
        return !ec;
    }

    std::optional<Thumbnail> LoadThumbnail(const std::filesystem::path &file)
    {
        std::ifstream in(file, std::ios::binary);
        std::array<char, 4> magic {};
        if(!in.read(magic.data(), magic.size()) || magic != kMagic)
        {
            return std::nullopt;
        }

        Thumbnail thumbnail;
        auto &info = thumbnail.info;
        for(auto *value: {&thumbnail.width, &thumbnail.height, &info.width, &info.height,
                          &info.meshes, &info.triangles, &info.materials, &info.joints})
        {
            if(!Read(in, *value))
            {
                return std::nullopt;
            }
        }
        std::uint32_t clips = 0;
        if(!Read(in, info.durationSec) || !Read(in, clips) || clips > kMaxClips ||
           thumbnail.width > kThumbnailSize || thumbnail.height > kThumbnailSize)
        {
            return std::nullopt;
        }
        for(std::uint32_t i = 0; i < clips; ++i)
        {
            std::uint32_t length = 0;
            if(!Read(in, length) || length > kMaxClipLength)
            {
                return std::nullopt;
            }
            std::string name(length, '\0');
            if(!in.read(name.data(), length))
            {
                return std::nullopt;
            }
            info.clips.push_back(std::move(name));
        }
        thumbnail.rgba.resize(static_cast<std::size_t>(thumbnail.width) * thumbnail.height * 4);
        if(!in.read(reinterpret_cast<char *>(thumbnail.rgba.data()),
                    static_cast<std::streamsize>(thumbnail.rgba.size())))
        {
            return std::nullopt;
        }
        return thumbnail;
    }
} // namespace editorassets
