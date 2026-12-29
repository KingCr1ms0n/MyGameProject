#include "Resource/Baking/BakedArtifactFormat.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>

#include "Resource/Baking/BakedChecksum.h"

namespace Aether::Resource::Baking
{

namespace
{

constexpr uint32_t kFlagHasNavConfig = 1u;
constexpr uint32_t kFlagHasRoadConfig = 2u;

constexpr uint32_t kSectionTerrain = 1u;
constexpr uint32_t kSectionVegetation = 2u;
constexpr uint32_t kSectionRoads = 4u;
constexpr uint32_t kSectionNavMesh = 8u;

struct ByteWriter
{
    explicit ByteWriter(std::vector<uint8_t>& target) noexcept : Out(target) {}

    void U8(uint8_t value) { Out.push_back(value); }
    void U16(uint16_t value)
    {
        U8(static_cast<uint8_t>(value & 0xFFu));
        U8(static_cast<uint8_t>((value >> 8) & 0xFFu));
    }
    void U32(uint32_t value)
    {
        U16(static_cast<uint16_t>(value & 0xFFFFu));
        U16(static_cast<uint16_t>((value >> 16) & 0xFFFFu));
    }
    void U64(uint64_t value)
    {
        U32(static_cast<uint32_t>(value & 0xFFFFFFFFull));
        U32(static_cast<uint32_t>((value >> 32) & 0xFFFFFFFFull));
    }
    void I32(int32_t value) { U32(static_cast<uint32_t>(value)); }
    void F32(float value) { U32(std::bit_cast<uint32_t>(value)); }
    void Raw(const uint8_t* data, std::size_t size)
    {
        if (size > 0u) Out.insert(Out.end(), data, data + size);
    }
    void Span(std::span<const uint8_t> data) { Raw(data.data(), data.size()); }

    std::vector<uint8_t>& Out;
};

struct ByteReader
{
    explicit ByteReader(std::span<const uint8_t> data) noexcept : Data(data) {}

    bool U8(uint8_t& out) noexcept
    {
        if (Offset >= Data.size()) return false;
        out = Data[Offset++];
        return true;
    }
    bool U16(uint16_t& out) noexcept
    {
        uint8_t lo = 0u, hi = 0u;
        if (!U8(lo) || !U8(hi)) return false;
        out = static_cast<uint16_t>(lo) | (static_cast<uint16_t>(hi) << 8);
        return true;
    }
    bool U32(uint32_t& out) noexcept
    {
        uint16_t lo = 0u, hi = 0u;
        if (!U16(lo) || !U16(hi)) return false;
        out = static_cast<uint32_t>(lo) | (static_cast<uint32_t>(hi) << 16);
        return true;
    }
    bool U64(uint64_t& out) noexcept
    {
        uint32_t lo = 0u, hi = 0u;
        if (!U32(lo) || !U32(hi)) return false;
        out = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
        return true;
    }
    bool I32(int32_t& out) noexcept
    {
        uint32_t bits = 0u;
        if (!U32(bits)) return false;
        out = static_cast<int32_t>(bits);
        return true;
    }
    bool F32(float& out) noexcept
    {
        uint32_t bits = 0u;
        if (!U32(bits)) return false;
        out = std::bit_cast<float>(bits);
        return true;
    }
    bool Span(std::span<const uint8_t>& out, std::size_t size) noexcept
    {
        if (size > Data.size() - Offset) return false;
        out = Data.subspan(Offset, size);
        Offset += size;
        return true;
    }
    bool AtEnd() const noexcept { return Offset == Data.size(); }

    std::span<const uint8_t> Data;
    std::size_t Offset = 0u;
};

void WriteNavConfig(ByteWriter& w, const Gameplay::NavMeshConfig& c)
{
    w.F32(c.CellSize);
    w.F32(c.VoxelSize);
    w.F32(c.VoxelHeight);
    w.F32(c.AgentRadius);
    w.F32(c.AgentHeight);
    w.F32(c.AgentMaxClimb);
    w.F32(c.AgentMaxSlopeDegrees);
    w.F32(c.MaxSimplificationError);
    w.F32(c.MaxEdgeLength);
    w.F32(c.MinRegionArea);
    w.F32(c.MergeRegionArea);
    w.F32(c.DetailSampleDistance);
    w.F32(c.DetailSampleMaxError);
    w.F32(c.VerticalPadding);
    w.F32(c.MaxBakeHeight);
    w.U32(c.MaxTiles);
    w.U32(c.MaxPolysPerTile);
    w.U32(c.MaxPathPolyCount);
    w.U32(c.MaxStraightPathPoints);
    w.U32(c.QueryNodePoolSize);
    w.U32(c.PartitionType);
}

bool ReadNavConfig(ByteReader& r, Gameplay::NavMeshConfig& c) noexcept
{
    return r.F32(c.CellSize) && r.F32(c.VoxelSize) && r.F32(c.VoxelHeight) &&
        r.F32(c.AgentRadius) && r.F32(c.AgentHeight) && r.F32(c.AgentMaxClimb) &&
        r.F32(c.AgentMaxSlopeDegrees) && r.F32(c.MaxSimplificationError) &&
        r.F32(c.MaxEdgeLength) && r.F32(c.MinRegionArea) && r.F32(c.MergeRegionArea) &&
        r.F32(c.DetailSampleDistance) && r.F32(c.DetailSampleMaxError) &&
        r.F32(c.VerticalPadding) && r.F32(c.MaxBakeHeight) &&
        r.U32(c.MaxTiles) && r.U32(c.MaxPolysPerTile) && r.U32(c.MaxPathPolyCount) &&
        r.U32(c.MaxStraightPathPoints) && r.U32(c.QueryNodePoolSize) &&
        r.U32(c.PartitionType);
}

void WriteRoadConfig(ByteWriter& w, const World::RoadConfig& c)
{
    w.F32(c.CellSize);
    w.F32(c.StationSpacing);
    w.F32(c.BlendWidth);
    w.F32(c.ConformOffset);
    w.F32(c.CrownHeight);
    w.F32(c.MaxGrade);
    w.F32(c.SmoothingRadius);
    w.F32(c.TextureTileMeters);
    w.F32(c.MaxCullDistance);
    w.F32(c.NodeSnapRadius);
    w.F32(c.IntersectionRadius);
    w.U32(c.ArcSamplesPerSegment);
    w.U32(c.MaxActiveCells);
    w.U8(c.ApplyEarthworksToSurface ? 1u : 0u);
}

bool ReadRoadConfig(ByteReader& r, World::RoadConfig& c) noexcept
{
    uint8_t flag = 0u;
    if (!r.F32(c.CellSize) || !r.F32(c.StationSpacing) || !r.F32(c.BlendWidth) ||
        !r.F32(c.ConformOffset) || !r.F32(c.CrownHeight) || !r.F32(c.MaxGrade) ||
        !r.F32(c.SmoothingRadius) || !r.F32(c.TextureTileMeters) ||
        !r.F32(c.MaxCullDistance) || !r.F32(c.NodeSnapRadius) ||
        !r.F32(c.IntersectionRadius) || !r.U32(c.ArcSamplesPerSegment) ||
        !r.U32(c.MaxActiveCells) || !r.U8(flag))
    {
        return false;
    }
    c.ApplyEarthworksToSurface = (flag != 0u);
    return true;
}

bool WriteCellSections(ByteWriter& w, const BakedCell& cell)
{
    w.I32(cell.Coord.X);
    w.I32(cell.Coord.Z);
    w.U64(cell.SourceHash);

    uint32_t mask = 0u;
    std::vector<uint8_t> terrainBytes;
    std::vector<uint8_t> vegetationBytes;
    std::vector<uint8_t> roadBytes;
    std::vector<uint8_t> navBytes;

    if (cell.HasTerrain)
    {
        if (!cell.Terrain.Serialize(terrainBytes)) return false;
        mask |= kSectionTerrain;
    }
    if (cell.HasVegetation)
    {
        const auto& v = cell.Vegetation;
        const std::size_t expected = static_cast<std::size_t>(v.Resolution) * v.Resolution;
        if (v.Resolution < 2u || v.Values.size() != expected ||
            v.Species.size() != expected)
        {
            return false;
        }
        ByteWriter vw(vegetationBytes);
        vw.U32(v.Resolution);
        vw.F32(v.WorldSize);
        vw.U32(static_cast<uint32_t>(v.Biome));
        vw.U32(static_cast<uint32_t>(v.Values.size()));
        vw.U32(static_cast<uint32_t>(v.Species.size()));
        for (float value : v.Values) vw.F32(value);
        vw.Span(v.Species);
        mask |= kSectionVegetation;
    }
    if (cell.HasRoads)
    {
        ByteWriter rw(roadBytes);
        rw.U32(static_cast<uint32_t>(cell.Roads.Roads.size()));
        for (const auto& road : cell.Roads.Roads)
        {
            rw.U32(road.RoadId);
            rw.U8(road.Closed ? 1u : 0u);
            rw.U32(static_cast<uint32_t>(road.ControlPoints.size()));
            for (const auto& p : road.ControlPoints)
            {
                rw.F32(p.Position.X);
                rw.F32(p.Position.Y);
                rw.F32(p.Position.Z);
                rw.F32(p.Width);
                rw.F32(p.ShoulderWidth);
                rw.F32(p.BankAngle);
                rw.F32(p.SurfaceType);
            }
        }
        mask |= kSectionRoads;
    }
    if (cell.HasNavMesh)
    {
        ByteWriter nw(navBytes);
        nw.U32(static_cast<uint32_t>(cell.NavTiles.size()));
        for (const auto& tile : cell.NavTiles)
        {
            nw.I32(tile.Coord.X);
            nw.I32(tile.Coord.Z);
            nw.I32(tile.TileX);
            nw.I32(tile.TileZ);
            nw.U32(static_cast<uint32_t>(tile.Data.size()));
            nw.Span(tile.Data);
        }
        mask |= kSectionNavMesh;
    }

    w.U32(mask);
    auto writeSection = [&w](const std::vector<uint8_t>& bytes)
    {
        w.U32(static_cast<uint32_t>(bytes.size()));
        w.Span(bytes);
    };
    if (mask & kSectionTerrain) writeSection(terrainBytes);
    if (mask & kSectionVegetation) writeSection(vegetationBytes);
    if (mask & kSectionRoads) writeSection(roadBytes);
    if (mask & kSectionNavMesh) writeSection(navBytes);
    return true;
}

bool ReadCellSections(ByteReader& r, BakedCell& cell, std::string& error)
{
    cell = BakedCell{};
    if (!r.I32(cell.Coord.X) || !r.I32(cell.Coord.Z) || !r.U64(cell.SourceHash))
    {
        error = "truncated cell header";
        return false;
    }
    uint32_t mask = 0u;
    if (!r.U32(mask) || (mask & ~(kSectionTerrain | kSectionVegetation |
        kSectionRoads | kSectionNavMesh)) != 0u)
    {
        error = "invalid cell section mask";
        return false;
    }

    auto section = [&r, &error, mask](uint32_t flag, const char* name,
        std::span<const uint8_t>& out) -> bool
    {
        if ((mask & flag) == 0u) return true;
        uint32_t length = 0u;
        if (!r.U32(length) || !r.Span(out, length))
        {
            error = std::string("truncated ") + name + " section";
            return false;
        }
        return true;
    };

    std::span<const uint8_t> terrainBytes;
    std::span<const uint8_t> vegetationBytes;
    std::span<const uint8_t> roadBytes;
    std::span<const uint8_t> navBytes;
    if (!section(kSectionTerrain, "terrain", terrainBytes) ||
        !section(kSectionVegetation, "vegetation", vegetationBytes) ||
        !section(kSectionRoads, "roads", roadBytes) ||
        !section(kSectionNavMesh, "navmesh", navBytes))
    {
        return false;
    }

    if (!terrainBytes.empty())
    {
        if (!cell.Terrain.Deserialize(terrainBytes.data(), terrainBytes.size()))
        {
            error = "invalid terrain codec payload";
            return false;
        }
        cell.HasTerrain = true;
    }
    if (!vegetationBytes.empty())
    {
        ByteReader vr(vegetationBytes);
        auto& v = cell.Vegetation;
        uint32_t valueCount = 0u, speciesCount = 0u;
        uint32_t biome = 0u;
        if (!vr.U32(v.Resolution) || !vr.F32(v.WorldSize) || !vr.U32(biome) ||
            !vr.U32(valueCount) || !vr.U32(speciesCount) ||
            v.Resolution < 2u ||
            static_cast<std::size_t>(v.Resolution) * v.Resolution > 1024u * 1024u ||
            valueCount != v.Resolution * v.Resolution ||
            speciesCount != valueCount ||
            biome >= static_cast<uint32_t>(World::VegetationBiome::Count))
        {
            error = "invalid vegetation section header";
            return false;
        }
        v.Biome = static_cast<World::VegetationBiome>(biome);
        v.Values.resize(valueCount);
        for (uint32_t i = 0u; i < valueCount; ++i)
        {
            if (!vr.F32(v.Values[i]))
            {
                error = "truncated vegetation values";
                return false;
            }
        }
        std::span<const uint8_t> species;
        if (!vr.Span(species, speciesCount) || !vr.AtEnd())
        {
            error = "truncated vegetation species";
            return false;
        }
        v.Species.assign(species.begin(), species.end());
        cell.HasVegetation = true;
    }
    if (!roadBytes.empty())
    {
        ByteReader rr(roadBytes);
        uint32_t roadCount = 0u;
        if (!rr.U32(roadCount) || roadCount > 65536u)
        {
            error = "invalid road section header";
            return false;
        }
        cell.Roads.Roads.reserve(roadCount);
        for (uint32_t i = 0u; i < roadCount; ++i)
        {
            BakedRoadSpline road;
            uint8_t closed = 0u;
            uint32_t pointCount = 0u;
            if (!rr.U32(road.RoadId) || !rr.U8(closed) || !rr.U32(pointCount) ||
                pointCount > 65536u)
            {
                error = "truncated road record";
                return false;
            }
            road.Closed = (closed != 0u);
            road.ControlPoints.reserve(pointCount);
            for (uint32_t p = 0u; p < pointCount; ++p)
            {
                World::RoadControlPoint cp;
                if (!rr.F32(cp.Position.X) || !rr.F32(cp.Position.Y) ||
                    !rr.F32(cp.Position.Z) || !rr.F32(cp.Width) ||
                    !rr.F32(cp.ShoulderWidth) || !rr.F32(cp.BankAngle) ||
                    !rr.F32(cp.SurfaceType))
                {
                    error = "truncated road control point";
                    return false;
                }
                road.ControlPoints.push_back(cp);
            }
            cell.Roads.Roads.push_back(std::move(road));
        }
        if (!rr.AtEnd())
        {
            error = "trailing road section bytes";
            return false;
        }
        cell.HasRoads = true;
    }
    if (!navBytes.empty())
    {
        ByteReader nr(navBytes);
        uint32_t tileCount = 0u;
        if (!nr.U32(tileCount) || tileCount > 65536u)
        {
            error = "invalid navmesh section header";
            return false;
        }
        cell.NavTiles.reserve(tileCount);
        for (uint32_t i = 0u; i < tileCount; ++i)
        {
            Gameplay::NavTileBlob blob;
            uint32_t length = 0u;
            if (!nr.I32(blob.Coord.X) || !nr.I32(blob.Coord.Z) ||
                !nr.I32(blob.TileX) || !nr.I32(blob.TileZ) || !nr.U32(length) ||
                length > 256u * 1024u * 1024u)
            {
                error = "truncated navmesh tile header";
                return false;
            }
            std::span<const uint8_t> data;
            if (!nr.Span(data, length) || length == 0u)
            {
                error = "truncated navmesh tile payload";
                return false;
            }
            blob.Data.assign(data.begin(), data.end());
            cell.NavTiles.push_back(std::move(blob));
        }
        if (!nr.AtEnd())
        {
            error = "trailing navmesh section bytes";
            return false;
        }
        cell.HasNavMesh = true;
    }
    return true;
}

} // namespace

const char* VersionStatusToString(VersionStatus status) noexcept
{
    switch (status)
    {
    case VersionStatus::Compatible: return "compatible";
    case VersionStatus::TooNew: return "too-new";
    case VersionStatus::TooOld: return "too-old";
    case VersionStatus::InvalidMagic: return "invalid-magic";
    case VersionStatus::InvalidHeader: return "invalid-header";
    default: return "unknown";
    }
}

VersionStatus CheckArtifactVersion(std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < kBakedArtifactHeaderSize) return VersionStatus::InvalidHeader;
    for (std::size_t i = 0u; i < 8u; ++i)
    {
        if (bytes[i] != static_cast<uint8_t>(kBakedArtifactMagic[i]))
        {
            return VersionStatus::InvalidMagic;
        }
    }
    ByteReader r(bytes.subspan(8u, 8u));
    uint32_t version = 0u, minCompatible = 0u;
    if (!r.U32(version) || !r.U32(minCompatible)) return VersionStatus::InvalidHeader;
    if (version > kBakedArtifactVersion) return VersionStatus::TooNew;
    if (version < kBakedArtifactMinCompatibleVersion ||
        minCompatible > kBakedArtifactVersion ||
        minCompatible > version)
    {
        return VersionStatus::TooOld;
    }
    return VersionStatus::Compatible;
}

bool BakedArtifact::Encode(std::vector<uint8_t>& out) const
{
    out.clear();
    std::vector<uint8_t> payload;
    ByteWriter w(payload);

    std::vector<uint8_t> navBytes;
    ByteWriter navWriter(navBytes);
    WriteNavConfig(navWriter, NavConfig);
    std::vector<uint8_t> roadBytes;
    ByteWriter roadWriter(roadBytes);
    WriteRoadConfig(roadWriter, RoadConfig);
    w.U32(static_cast<uint32_t>(navBytes.size()));
    w.Span(navBytes);
    w.U32(static_cast<uint32_t>(roadBytes.size()));
    w.Span(roadBytes);

    for (const auto& cell : Cells)
    {
        if (!WriteCellSections(w, cell)) return false;
    }

    const uint64_t payloadChecksum = Fnv1a64(payload);
    const uint32_t flags = kFlagHasNavConfig | kFlagHasRoadConfig;

    std::vector<uint8_t> header;
    header.reserve(kBakedArtifactHeaderSize);
    ByteWriter hw(header);
    hw.Raw(reinterpret_cast<const uint8_t*>(kBakedArtifactMagic), 8u);
    hw.U32(Version);
    hw.U32(kBakedArtifactMinCompatibleVersion);
    hw.U32(flags);
    hw.U32(static_cast<uint32_t>(Cells.size()));
    hw.F32(CellSize);
    hw.U32(0u);
    hw.U64(static_cast<uint64_t>(payload.size()));
    hw.U64(SourceHash);
    hw.U64(payloadChecksum);
    hw.U64(0u);
    const uint64_t headerChecksum =
        Fnv1a64(std::span<const uint8_t>(header.data(), kBakedArtifactHeaderChecksumOffset));
    hw.U64(headerChecksum);

    out.reserve(header.size() + payload.size());
    out.insert(out.end(), header.begin(), header.end());
    out.insert(out.end(), payload.begin(), payload.end());
    return true;
}

bool BakedArtifact::EncodeToFile(const std::filesystem::path& path) const
{
    std::vector<uint8_t> bytes;
    if (!Encode(bytes)) return false;
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file.write(reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    return file.good();
}

bool BakedArtifact::Decode(std::span<const uint8_t> bytes,
    BakedArtifact& out, std::string& error)
{
    out = BakedArtifact{};
    const VersionStatus status = CheckArtifactVersion(bytes);
    if (status != VersionStatus::Compatible)
    {
        error = std::string("incompatible baked artifact: ") + VersionStatusToString(status);
        return false;
    }
    ByteReader hr(bytes.subspan(8u, kBakedArtifactHeaderChecksumOffset - 8u));
    uint32_t version = 0u, minCompatible = 0u, flags = 0u, cellCount = 0u;
    uint32_t reserved32 = 0u;
    uint64_t payloadBytes = 0u, sourceHash = 0u, payloadChecksum = 0u, reserved64 = 0u;
    if (!hr.U32(version) || !hr.U32(minCompatible) || !hr.U32(flags) ||
        !hr.U32(cellCount) || !hr.F32(out.CellSize) || !hr.U32(reserved32) ||
        !hr.U64(payloadBytes) || !hr.U64(sourceHash) || !hr.U64(payloadChecksum) ||
        !hr.U64(reserved64))
    {
        error = "truncated baked artifact header";
        return false;
    }
    out.Version = version;
    out.SourceHash = sourceHash;

    ByteReader checksumReader(bytes.subspan(kBakedArtifactHeaderChecksumOffset, 8u));
    uint64_t storedHeaderChecksum = 0u;
    if (!checksumReader.U64(storedHeaderChecksum))
    {
        error = "missing baked artifact header checksum";
        return false;
    }
    const uint64_t actualHeaderChecksum =
        Fnv1a64(bytes.subspan(0u, kBakedArtifactHeaderChecksumOffset));
    if (storedHeaderChecksum != actualHeaderChecksum)
    {
        error = "baked artifact header checksum mismatch";
        return false;
    }
    if (bytes.size() != kBakedArtifactHeaderSize + payloadBytes)
    {
        error = "baked artifact payload size mismatch";
        return false;
    }
    const std::span<const uint8_t> payload =
        bytes.subspan(kBakedArtifactHeaderSize, static_cast<std::size_t>(payloadBytes));
    if (Fnv1a64(payload) != payloadChecksum)
    {
        error = "baked artifact payload checksum mismatch";
        return false;
    }

    ByteReader r(payload);
    std::span<const uint8_t> navBytes;
    std::span<const uint8_t> roadBytes;
    uint32_t navSize = 0u, roadSize = 0u;
    if (!r.U32(navSize) || !r.Span(navBytes, navSize) ||
        !r.U32(roadSize) || !r.Span(roadBytes, roadSize))
    {
        error = "truncated baked artifact global settings";
        return false;
    }
    if ((flags & kFlagHasNavConfig) != 0u)
    {
        ByteReader nr(navBytes);
        if (!ReadNavConfig(nr, out.NavConfig) || !nr.AtEnd())
        {
            error = "invalid baked navmesh config";
            return false;
        }
    }
    if ((flags & kFlagHasRoadConfig) != 0u)
    {
        ByteReader rr(roadBytes);
        if (!ReadRoadConfig(rr, out.RoadConfig) || !rr.AtEnd())
        {
            error = "invalid baked road config";
            return false;
        }
    }

    out.Cells.reserve(cellCount);
    for (uint32_t i = 0u; i < cellCount; ++i)
    {
        BakedCell cell;
        if (!ReadCellSections(r, cell, error)) return false;
        if (i > 0u)
        {
            const auto& prev = out.Cells.back().Coord;
            if (cell.Coord.Z < prev.Z ||
                (cell.Coord.Z == prev.Z && cell.Coord.X <= prev.X))
            {
                error = "baked artifact cells are not strictly sorted";
                return false;
            }
        }
        out.Cells.push_back(std::move(cell));
    }
    if (!r.AtEnd())
    {
        error = "trailing baked artifact payload bytes";
        return false;
    }
    return true;
}

bool BakedArtifact::DecodeFromFile(const std::filesystem::path& path,
    BakedArtifact& out, std::string& error)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        error = "cannot open baked artifact: " + path.string();
        return false;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    const std::string text = buffer.str();
    return Decode(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(text.data()), text.size()), out, error);
}

bool BakedArtifact::VerifyFile(const std::filesystem::path& path, std::string& error)
{
    BakedArtifact artifact;
    return DecodeFromFile(path, artifact, error);
}

} // namespace Aether::Resource::Baking
