// Exports the procedural manor geometry as real glTF 2.0 assets:
//   Content/Models/ManorEstate.gltf  -> external PNG textures + embedded base64 buffer
//   Content/Models/ManorEstate.glb   -> GLB 2.0 container with embedded PNG textures
//
// The generator converts engine left-handed geometry into glTF right-handed
// Y-up space (negate Z, reverse winding) so Assimp's
// aiProcess_ConvertToLeftHanded restores the exact engine geometry on import.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "Renderer/Geometry/ManorGeometry.h"

namespace
{

using namespace Aether::Renderer;

std::string JsonString(std::string_view value)
{
    std::string out;
    out.reserve(value.size() + 2);
    out.push_back('"');
    for (char ch : value)
    {
        switch (ch)
        {
        case '\\': out += "\\\\"; break;
        case '"':  out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:   out.push_back(ch); break;
        }
    }
    out.push_back('"');
    return out;
}

std::string FormatFloat(float value)
{
    std::ostringstream ss;
    ss.precision(7);
    ss << value;
    return ss.str();
}

std::string Base64Encode(const uint8_t* data, std::size_t size)
{
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    for (std::size_t i = 0; i < size; i += 3)
    {
        const uint32_t b0 = data[i];
        const uint32_t b1 = (i + 1 < size) ? data[i + 1] : 0;
        const uint32_t b2 = (i + 2 < size) ? data[i + 2] : 0;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kAlphabet[(triple >> 18) & 0x3F]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3F]);
        out.push_back(i + 1 < size ? kAlphabet[(triple >> 6) & 0x3F] : '=');
        out.push_back(i + 2 < size ? kAlphabet[triple & 0x3F] : '=');
    }
    return out;
}

std::vector<uint8_t> ReadFileBytes(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
}

struct BufferView
{
    uint32_t Offset = 0;
    uint32_t Length = 0;
    uint32_t Target = 0;
};

struct Accessor
{
    uint32_t BufferView = 0;
    uint32_t ComponentType = 0;
    uint32_t Count = 0;
    std::string Type;
    std::array<float, 3> Min{};
    std::array<float, 3> Max{};
    bool HasBounds = false;
};

struct TextureSlot
{
    const char* Name;
    const char* BaseColorFile;
    const char* NormalFile;
    const char* MetallicRoughnessFile;
    bool HasNormal;
    bool HasMetallicRoughness;
};

constexpr std::array<TextureSlot, kManorMaterialSlotCount> kTextureSlots{{
    { "Stone",       "ManorStone_BaseColor.png",   "ManorStone_Normal.png", "ManorStone_MetallicRoughness.png", true,  true  },
    { "Roof",        "ManorRoof_BaseColor.png",    "ManorRoof_Normal.png",  nullptr,                            true,  false },
    { "Trim",        "ManorTrim_BaseColor.png",    "ManorStone_Normal.png", nullptr,                            true,  false },
    { "Wood",        "ManorWood_BaseColor.png",    nullptr,                 nullptr,                            false, false },
    { "Glass",       "ManorGlass_BaseColor.png",   nullptr,                 nullptr,                            false, false },
    { "Lawn",        "ManorLawn_BaseColor.png",    nullptr,                 nullptr,                            false, false },
    { "Gravel",      "ManorGravel_BaseColor.png",  nullptr,                 nullptr,                            false, false },
    { "Foliage",     "ManorFoliage_BaseColor.png", nullptr,                 nullptr,                            false, false },
    { "LanternGlow", "ManorLantern_BaseColor.png", nullptr,                 nullptr,                            false, false },
}};

struct GltfBuilder
{
    std::vector<uint8_t> Binary;
    std::vector<BufferView> Views;
    std::vector<Accessor> Accessors;

    uint32_t AppendBytes(const void* data, std::size_t size, uint32_t target = 0)
    {
        while (Binary.size() % 4 != 0) Binary.push_back(0);
        const uint32_t offset = static_cast<uint32_t>(Binary.size());
        const auto* bytes = static_cast<const uint8_t*>(data);
        Binary.insert(Binary.end(), bytes, bytes + size);
        BufferView view;
        view.Offset = offset;
        view.Length = static_cast<uint32_t>(size);
        view.Target = target;
        Views.push_back(view);
        return static_cast<uint32_t>(Views.size() - 1);
    }

    uint32_t AddAccessor(
        uint32_t viewIndex, uint32_t componentType, uint32_t count,
        std::string_view type, const float* min = nullptr, const float* max = nullptr)
    {
        Accessor accessor;
        accessor.BufferView = viewIndex;
        accessor.ComponentType = componentType;
        accessor.Count = count;
        accessor.Type = std::string(type);
        if (min && max)
        {
            accessor.HasBounds = true;
            for (uint32_t i = 0; i < 3; ++i)
            {
                accessor.Min[i] = min[i];
                accessor.Max[i] = max[i];
            }
        }
        Accessors.push_back(std::move(accessor));
        return static_cast<uint32_t>(Accessors.size() - 1);
    }
};

std::string BuildViewsJson(const GltfBuilder& builder)
{
    std::ostringstream ss;
    ss << "[";
    for (std::size_t i = 0; i < builder.Views.size(); ++i)
    {
        if (i) ss << ",";
        const BufferView& v = builder.Views[i];
        ss << "{\"buffer\":0,\"byteOffset\":" << v.Offset
           << ",\"byteLength\":" << v.Length;
        if (v.Target) ss << ",\"target\":" << v.Target;
        ss << "}";
    }
    ss << "]";
    return ss.str();
}

std::string BuildAccessorsJson(const GltfBuilder& builder)
{
    std::ostringstream ss;
    ss << "[";
    for (std::size_t i = 0; i < builder.Accessors.size(); ++i)
    {
        if (i) ss << ",";
        const Accessor& a = builder.Accessors[i];
        ss << "{\"bufferView\":" << a.BufferView
           << ",\"componentType\":" << a.ComponentType
           << ",\"count\":" << a.Count
           << ",\"type\":" << JsonString(a.Type);
        if (a.HasBounds)
        {
            ss << ",\"min\":[" << FormatFloat(a.Min[0]) << "," << FormatFloat(a.Min[1])
               << "," << FormatFloat(a.Min[2]) << "],\"max\":["
               << FormatFloat(a.Max[0]) << "," << FormatFloat(a.Max[1]) << ","
               << FormatFloat(a.Max[2]) << "]";
        }
        ss << "}";
    }
    ss << "]";
    return ss.str();
}

bool WriteGlb(
    const std::filesystem::path& path, const std::string& json,
    const std::vector<uint8_t>& binary)
{
    const uint32_t paddedJsonSize =
        static_cast<uint32_t>((json.size() + 3) / 4 * 4);
    const uint32_t paddedBinSize =
        static_cast<uint32_t>((binary.size() + 3) / 4 * 4);
    const uint32_t totalLength = 12 + 8 + paddedJsonSize + 8 + paddedBinSize;

    std::ofstream file(path, std::ios::binary);
    if (!file) return false;

    uint32_t header[3] = { 0x46546C67u, 2u, totalLength };
    file.write(reinterpret_cast<const char*>(header), sizeof(header));

    uint32_t jsonHeader[2] = { paddedJsonSize, 0x4E4F534Au };
    file.write(reinterpret_cast<const char*>(jsonHeader), sizeof(jsonHeader));
    file.write(json.data(), static_cast<std::streamsize>(json.size()));
    for (uint32_t i = static_cast<uint32_t>(json.size()); i < paddedJsonSize; ++i)
    {
        file.put(' ');
    }

    uint32_t binHeader[2] = { paddedBinSize, 0x004E4942u };
    file.write(reinterpret_cast<const char*>(binHeader), sizeof(binHeader));
    if (!binary.empty())
    {
        file.write(reinterpret_cast<const char*>(binary.data()),
            static_cast<std::streamsize>(binary.size()));
    }
    for (uint32_t i = static_cast<uint32_t>(binary.size()); i < paddedBinSize; ++i)
    {
        file.put('\0');
    }
    return file.good();
}

} // namespace

int main(int argc, char** argv)
{
    const std::filesystem::path root = argc > 1
        ? std::filesystem::path(argv[1]) : std::filesystem::current_path();
    const std::filesystem::path modelDir = root / "Content" / "Models";
    const std::filesystem::path textureDir = root / "Content" / "Textures";
    std::filesystem::create_directories(modelDir);

    const ManorGeometryData geometry = ManorGeometry::Build();
    const auto& materials = ManorGeometry::GetMaterials();
    GltfBuilder builder;

    // Load unique PNG textures referenced by the manor materials.
    std::vector<std::string> textureNames;
    auto addTexture = [&](const char* fileName) -> int32_t
    {
        for (std::size_t i = 0; i < textureNames.size(); ++i)
        {
            if (textureNames[i] == fileName) return static_cast<int32_t>(i);
        }
        const auto bytes = ReadFileBytes(textureDir / fileName);
        if (bytes.empty())
        {
            std::cerr << "Missing texture: " << (textureDir / fileName) << "\n";
            return -1;
        }
        textureNames.emplace_back(fileName);
        builder.AppendBytes(bytes.data(), bytes.size());
        return static_cast<int32_t>(textureNames.size() - 1);
    };

    std::array<int32_t, kManorMaterialSlotCount> baseColorTexture{};
    std::array<int32_t, kManorMaterialSlotCount> normalTexture{};
    std::array<int32_t, kManorMaterialSlotCount> mrTexture{};
    for (uint32_t i = 0; i < kManorMaterialSlotCount; ++i)
    {
        baseColorTexture[i] = addTexture(kTextureSlots[i].BaseColorFile);
        normalTexture[i] = kTextureSlots[i].HasNormal
            ? addTexture(kTextureSlots[i].NormalFile) : -1;
        mrTexture[i] = kTextureSlots[i].HasMetallicRoughness
            ? addTexture(kTextureSlots[i].MetallicRoughnessFile) : -1;
        if (baseColorTexture[i] < 0 ||
            (kTextureSlots[i].HasNormal && normalTexture[i] < 0) ||
            (kTextureSlots[i].HasMetallicRoughness && mrTexture[i] < 0))
        {
            return 1;
        }
    }

    // Convert each material slot's MeshData into a glTF mesh + primitive.
    std::ostringstream meshesJson;
    meshesJson << "[";
    for (uint32_t slot = 0; slot < kManorMaterialSlotCount; ++slot)
    {
        const MeshData& data = geometry.Parts[slot].Data;
        if (data.Vertices.empty() || data.Indices.empty())
        {
            std::cerr << "Empty geometry for slot " << slot << "\n";
            return 1;
        }
        std::vector<float> positions;
        std::vector<float> normals;
        std::vector<float> uvs;
        std::vector<float> tangents;
        positions.reserve(data.Vertices.size() * 3);
        normals.reserve(data.Vertices.size() * 3);
        uvs.reserve(data.Vertices.size() * 2);
        tangents.reserve(data.Vertices.size() * 4);
        float minPos[3] = { 1e9f, 1e9f, 1e9f };
        float maxPos[3] = { -1e9f, -1e9f, -1e9f };
        for (const Vertex& v : data.Vertices)
        {
            const float px = v.Position.X;
            const float py = v.Position.Y;
            const float pz = -v.Position.Z; // right-handed glTF
            positions.push_back(px); positions.push_back(py); positions.push_back(pz);
            minPos[0] = std::min(minPos[0], px);
            minPos[1] = std::min(minPos[1], py);
            minPos[2] = std::min(minPos[2], pz);
            maxPos[0] = std::max(maxPos[0], px);
            maxPos[1] = std::max(maxPos[1], py);
            maxPos[2] = std::max(maxPos[2], pz);
            normals.push_back(v.Normal.X);
            normals.push_back(v.Normal.Y);
            normals.push_back(-v.Normal.Z);
            uvs.push_back(v.UV.X);
            uvs.push_back(v.UV.Y);
            tangents.push_back(v.Tangent.X);
            tangents.push_back(v.Tangent.Y);
            tangents.push_back(-v.Tangent.Z);
            tangents.push_back(v.Tangent.W);
        }
        std::vector<uint32_t> indices;
        indices.reserve(data.Indices.size());
        for (std::size_t i = 0; i + 2 < data.Indices.size(); i += 3)
        {
            indices.push_back(data.Indices[i]);
            indices.push_back(data.Indices[i + 2]); // reversed winding
            indices.push_back(data.Indices[i + 1]);
        }

        const uint32_t posView = builder.AppendBytes(
            positions.data(), positions.size() * sizeof(float), 34962);
        const uint32_t nrmView = builder.AppendBytes(
            normals.data(), normals.size() * sizeof(float), 34962);
        const uint32_t uvView = builder.AppendBytes(
            uvs.data(), uvs.size() * sizeof(float), 34962);
        const uint32_t tanView = builder.AppendBytes(
            tangents.data(), tangents.size() * sizeof(float), 34962);
        const uint32_t idxView = builder.AppendBytes(
            indices.data(), indices.size() * sizeof(uint32_t), 34963);

        const uint32_t posAcc = builder.AddAccessor(
            posView, 5126, static_cast<uint32_t>(data.Vertices.size()), "VEC3", minPos, maxPos);
        const uint32_t nrmAcc = builder.AddAccessor(
            nrmView, 5126, static_cast<uint32_t>(data.Vertices.size()), "VEC3");
        const uint32_t uvAcc = builder.AddAccessor(
            uvView, 5126, static_cast<uint32_t>(data.Vertices.size()), "VEC2");
        const uint32_t tanAcc = builder.AddAccessor(
            tanView, 5126, static_cast<uint32_t>(data.Vertices.size()), "VEC4");
        const uint32_t idxAcc = builder.AddAccessor(
            idxView, 5125, static_cast<uint32_t>(indices.size()), "SCALAR");

        if (slot) meshesJson << ",";
        meshesJson << "{\"name\":" << JsonString(kTextureSlots[slot].Name)
                   << ",\"primitives\":[{\"attributes\":{"
                   << "\"POSITION\":" << posAcc << ",\"NORMAL\":" << nrmAcc
                   << ",\"TANGENT\":" << tanAcc << ",\"TEXCOORD_0\":" << uvAcc
                   << "},\"indices\":" << idxAcc << ",\"material\":" << slot
                   << ",\"mode\":4}]}";
    }
    meshesJson << "]";

    // glTF texture / sampler / material declarations.
    std::ostringstream texturesJson;
    texturesJson << "[";
    for (std::size_t i = 0; i < textureNames.size(); ++i)
    {
        if (i) texturesJson << ",";
        texturesJson << "{\"sampler\":0,\"source\":" << i << "}";
    }
    texturesJson << "]";

    std::ostringstream materialsJson;
    materialsJson << "[";
    for (uint32_t i = 0; i < kManorMaterialSlotCount; ++i)
    {
        if (i) materialsJson << ",";
        const auto& mat = materials[i];
        materialsJson << "{\"name\":" << JsonString(mat.Name ? mat.Name : kTextureSlots[i].Name)
                      << ",\"pbrMetallicRoughness\":{"
                      << "\"baseColorFactor\":["
                      << FormatFloat(mat.BaseColor.X) << "," << FormatFloat(mat.BaseColor.Y)
                      << "," << FormatFloat(mat.BaseColor.Z) << ","
                      << FormatFloat(mat.BaseColor.W) << "],"
                      << "\"metallicFactor\":" << FormatFloat(mat.Metallic) << ","
                      << "\"roughnessFactor\":" << FormatFloat(mat.Roughness) << ","
                      << "\"baseColorTexture\":{\"index\":" << baseColorTexture[i] << "}";
        if (mrTexture[i] >= 0)
        {
            materialsJson << ",\"metallicRoughnessTexture\":{\"index\":" << mrTexture[i] << "}";
        }
        materialsJson << "}";
        if (normalTexture[i] >= 0)
        {
            materialsJson << ",\"normalTexture\":{\"index\":" << normalTexture[i]
                          << ",\"scale\":0.65}";
        }
        const float emissiveScale = mat.EmissiveIntensity;
        materialsJson << ",\"emissiveFactor\":["
                      << FormatFloat(std::min(1.0f, mat.EmissiveColor.X * emissiveScale)) << ","
                      << FormatFloat(std::min(1.0f, mat.EmissiveColor.Y * emissiveScale)) << ","
                      << FormatFloat(std::min(1.0f, mat.EmissiveColor.Z * emissiveScale))
                      << "],\"doubleSided\":false}";
    }
    materialsJson << "]";

    // Two-level node hierarchy so the import path exercises parent-child transforms.
    const std::ostringstream nodesJson = [&]()
    {
        std::ostringstream ss;
        ss << "["
           << "{\"name\":\"ManorEstate\",\"children\":[1,2]},"
           << "{\"name\":\"Building\",\"children\":[3,4,5,6,7,11]},"
           << "{\"name\":\"Grounds\",\"children\":[8,9,10]}";
        for (uint32_t i = 0; i < kManorMaterialSlotCount; ++i)
        {
            ss << ",{\"name\":" << JsonString(kTextureSlots[i].Name)
               << ",\"mesh\":" << i << "}";
        }
        ss << "]";
        return ss;
    }();

    const auto writeDocument = [&](bool glb)
    {
        std::ostringstream imagesJson;
        imagesJson << "[";
        for (std::size_t i = 0; i < textureNames.size(); ++i)
        {
            if (i) imagesJson << ",";
            if (glb)
            {
                // Images were appended to Binary first, one bufferView each.
                imagesJson << "{\"bufferView\":" << i << ",\"mimeType\":\"image/png\"}";
            }
            else
            {
                imagesJson << "{\"uri\":" << JsonString("../textures/" + textureNames[i]) << "}";
            }
        }
        imagesJson << "]";

        std::ostringstream buffersJson;
        buffersJson << "[{\"byteLength\":" << builder.Binary.size();
        if (!glb)
        {
            buffersJson << ",\"uri\":\"data:application/octet-stream;base64,"
                        << Base64Encode(builder.Binary.data(), builder.Binary.size()) << "\"";
        }
        buffersJson << "}]";

        std::ostringstream json;
        json << "{\"asset\":{\"version\":\"2.0\",\"generator\":\"AetherEngine ManorAssetGenerator\"},"
             << "\"scene\":0,\"scenes\":[{\"name\":\"ManorEstate\",\"nodes\":[0]}],"
             << "\"nodes\":" << nodesJson.str() << ","
             << "\"meshes\":" << meshesJson.str() << ","
             << "\"materials\":" << materialsJson.str() << ","
             << "\"textures\":" << texturesJson.str() << ","
             << "\"samplers\":[{\"magFilter\":9729,\"minFilter\":9987,\"wrapS\":10497,\"wrapT\":10497}],"
             << "\"images\":" << imagesJson.str() << ","
             << "\"accessors\":" << BuildAccessorsJson(builder) << ","
             << "\"bufferViews\":" << BuildViewsJson(builder) << ","
             << "\"buffers\":" << buffersJson.str() << "}";

        if (glb)
        {
            const auto path = modelDir / "ManorEstate.glb";
            if (!WriteGlb(path, json.str(), builder.Binary))
            {
                std::cerr << "Failed to write " << path << "\n";
                return false;
            }
            std::cout << "wrote " << path << " (" << std::filesystem::file_size(path)
                      << " bytes)\n";
        }
        else
        {
            const auto path = modelDir / "ManorEstate.gltf";
            std::ofstream file(path, std::ios::binary);
            file << json.str();
            if (!file.good())
            {
                std::cerr << "Failed to write " << path << "\n";
                return false;
            }
            std::cout << "wrote " << path << " (" << std::filesystem::file_size(path)
                      << " bytes)\n";
        }
        return true;
    };

    if (!writeDocument(false) || !writeDocument(true))
    {
        return 1;
    }
    std::cout << geometry.VertexCount << " vertices, " << geometry.TriangleCount
              << " triangles, " << textureNames.size() << " textures\n";
    return 0;
}
