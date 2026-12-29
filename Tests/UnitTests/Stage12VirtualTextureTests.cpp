#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <vector>

#include "Game/GameConfig.h"
#include "Renderer/Texture/VirtualTexture.h"
#include "Renderer/Texture/VirtualTextureFeedback.h"
#include "Renderer/Texture/VirtualTexturePageTable.h"
#include "Renderer/Texture/VirtualTexturePhysicalPool.h"
#include "Scene/Serialization/Json.h"

namespace
{

using Aether::Game::GameConfig;
using Aether::Renderer::VirtualTextureConfig;
using Aether::Renderer::VirtualTextureDeviceCaps;
using Aether::Renderer::VirtualTextureFeedback;
using Aether::Renderer::VirtualTextureFeedbackResult;
using Aether::Renderer::VirtualTextureFeedbackStatus;
using Aether::Renderer::VirtualTexturePageEntry;
using Aether::Renderer::VirtualTexturePageTable;
using Aether::Renderer::VirtualTexturePhysicalPool;
using Aether::Renderer::VirtualTextureSample;
using Aether::Renderer::VirtualTextureSystem;
using Aether::Renderer::VirtualPageKey;
using Aether::Scene::Serialization::JsonValue;

VirtualTextureConfig MakeConfig(uint32_t poolSlots = 8u, uint32_t loadsPerFrame = 4u)
{
    VirtualTextureConfig config{};
    config.RootPageCount = 2u;
    config.MipCount = 3u; // coarsest mip=2 has 2x2, mip=1 has 4x4, mip=0 has 8x8
    config.PageSize = 64u;
    config.PhysicalPageCount = poolSlots;
    config.MaxLoadsPerFrame = loadsPerFrame;
    config.FeedbackWidth = 32u;
    config.FeedbackHeight = 32u;
    return config;
}

TEST(Stage12VirtualTexture, PageTableMappingMatchesFlattenedHlslLayout)
{
    const VirtualTextureConfig config = MakeConfig();
    VirtualTexturePhysicalPool pool;
    ASSERT_TRUE(pool.Initialize(config.PhysicalPageCount, config.PageSize));
    VirtualTexturePageTable table;
    ASSERT_TRUE(table.Initialize(config, pool));

    EXPECT_EQ(table.PagesPerRow(2u), 2u);
    EXPECT_EQ(table.PagesPerRow(1u), 4u);
    EXPECT_EQ(table.PagesPerRow(0u), 8u);
    EXPECT_EQ(table.MipOffset(2u), 0u);
    EXPECT_EQ(table.MipOffset(1u), 4u);
    EXPECT_EQ(table.MipOffset(0u), 20u);
    EXPECT_EQ(table.GetTotalEntryCount(), 84u); // 4 + 16 + 64

    const VirtualPageKey coarsest{ 2u, 1u, 1u };
    const VirtualPageKey finest{ 0u, 7u, 3u };
    EXPECT_EQ(table.PageTableIndex(coarsest), 3u);
    EXPECT_EQ(table.PageTableIndex(finest), 20u + 3u * 8u + 7u);
    EXPECT_FALSE(table.IsValidKey({ 0u, 8u, 0u }));
    EXPECT_FALSE(table.IsValidKey({ 3u, 0u, 0u }));

    uint32_t evictedSlot = VirtualTexturePageTable::kInvalidSlot;
    uint32_t assignedSlot = VirtualTexturePageTable::kInvalidSlot;
    EXPECT_TRUE(table.Map(coarsest, &evictedSlot, &assignedSlot));
    EXPECT_EQ(evictedSlot, VirtualTexturePageTable::kInvalidSlot);
    EXPECT_EQ(assignedSlot, 0u);
    EXPECT_EQ(table.GetPhysicalSlot(coarsest), 0u);
    EXPECT_TRUE(table.Contains(coarsest));
    EXPECT_EQ(table.GetResidentCountAtMip(2u), 1u);

    std::vector<uint32_t> entries;
    ASSERT_EQ(table.BuildPageTableEntries(entries), 84u);
    const uint32_t packed = entries[table.PageTableIndex(coarsest)];
    EXPECT_TRUE(VirtualTexturePageEntry::IsResident(packed));
    EXPECT_EQ(VirtualTexturePageEntry::GetSlot(packed), 0u);
    EXPECT_EQ(VirtualTexturePageEntry::GetMip(packed), 2u);
    EXPECT_EQ(VirtualTexturePageEntry::GetGeneration(packed),
              pool.GetSlotGeneration(0u));
    EXPECT_EQ(entries[0u], 0u); // non-resident page is zero

    // Re-mapping a resident page refreshes LRU without consuming a new slot.
    const uint64_t mapCount = table.GetMapCount();
    EXPECT_FALSE(table.Map(coarsest));
    EXPECT_EQ(table.GetMapCount(), mapCount);
    EXPECT_EQ(table.GetResidentCount(), 1u);
}

TEST(Stage12VirtualTexture, PhysicalPoolLruEvictsLeastRecentlyUsedSlot)
{
    VirtualTexturePhysicalPool pool;
    ASSERT_TRUE(pool.Initialize(3u, 64u));
    EXPECT_EQ(pool.Allocate(), 0u);
    EXPECT_EQ(pool.Allocate(), 1u);
    EXPECT_EQ(pool.Allocate(), 2u);
    EXPECT_EQ(pool.GetFreeCount(), 0u);
    EXPECT_EQ(pool.GetEvictionCount(), 0u);

    EXPECT_TRUE(pool.Touch(0u));
    EXPECT_EQ(pool.GetEvictionCandidate(), 1u);
    const uint32_t generationBefore = pool.GetSlotGeneration(1u);
    EXPECT_EQ(pool.Allocate(), 1u); // evicts slot 1
    EXPECT_EQ(pool.GetEvictionCount(), 1u);
    EXPECT_GT(pool.GetSlotGeneration(1u), generationBefore);

    EXPECT_FALSE(pool.Touch(99u));
    EXPECT_FALSE(pool.Release(99u));
    EXPECT_TRUE(pool.Release(2u));
    EXPECT_EQ(pool.GetFreeCount(), 1u);
    EXPECT_EQ(pool.Allocate(), 2u);
    EXPECT_EQ(pool.GetEvictionCount(), 1u);
}

TEST(Stage12VirtualTexture, PageTableReportsForcedEvictionAndExplicitEviction)
{
    const VirtualTextureConfig config = MakeConfig(2u);
    VirtualTexturePhysicalPool pool;
    ASSERT_TRUE(pool.Initialize(config.PhysicalPageCount, config.PageSize));
    VirtualTexturePageTable table;
    ASSERT_TRUE(table.Initialize(config, pool));

    const VirtualPageKey a{ 2u, 0u, 0u };
    const VirtualPageKey b{ 2u, 1u, 0u };
    const VirtualPageKey c{ 2u, 0u, 1u };
    EXPECT_TRUE(table.Map(a));
    EXPECT_TRUE(table.Map(b));
    EXPECT_TRUE(table.Touch(a));

    uint32_t evictedSlot = VirtualTexturePageTable::kInvalidSlot;
    uint32_t assignedSlot = VirtualTexturePageTable::kInvalidSlot;
    VirtualPageKey evictedKey{};
    EXPECT_TRUE(table.Map(c, &evictedSlot, &assignedSlot, &evictedKey));
    EXPECT_EQ(evictedSlot, assignedSlot);
    EXPECT_EQ(evictedKey, b); // a was touched, so b is LRU
    EXPECT_FALSE(table.Contains(b));
    EXPECT_EQ(table.GetResidentCount(), 2u);

    EXPECT_TRUE(table.Unmap(a));
    EXPECT_EQ(table.GetResidentCount(), 1u);
    EXPECT_EQ(pool.GetFreeCount(), 1u);
    EXPECT_FALSE(table.Unmap(a));

    EXPECT_TRUE(table.Map(b));
    EXPECT_EQ(table.EvictLeastRecentlyUsed(1u), 1u);
    EXPECT_EQ(table.GetResidentCount(), 1u);
}

TEST(Stage12VirtualTexture, FeedbackEncodeDecodeRoundTrip)
{
    const uint32_t encoded = VirtualTextureFeedback::Encode(
        123u, 456u, 5u, VirtualTextureFeedbackStatus::Locked);
    VirtualPageKey key{};
    VirtualTextureFeedbackStatus status = VirtualTextureFeedbackStatus::Invalid;
    ASSERT_TRUE(VirtualTextureFeedback::Decode(encoded, key, status));
    EXPECT_EQ(key, (VirtualPageKey{ 5u, 123u, 456u }));
    EXPECT_EQ(status, VirtualTextureFeedbackStatus::Locked);
    EXPECT_NE(encoded & 0x80000000u, 0u);

    EXPECT_FALSE(VirtualTextureFeedback::Decode(0u, key, status));
    EXPECT_FALSE(VirtualTextureFeedback::Decode(0x7FFFFFFFu, key, status));
}

TEST(Stage12VirtualTexture, FeedbackParsingDeduplicatesAndFiltersInvalidEntries)
{
    VirtualTextureFeedback feedback;
    ASSERT_TRUE(feedback.Initialize(3u, 2u)); // mip2:2x2, mip1:4x4, mip0:8x8

    const std::array<uint32_t, 9> raw = {
        VirtualTextureFeedback::Encode(3u, 2u, 0u), // valid finest
        VirtualTextureFeedback::Encode(3u, 2u, 0u), // duplicate
        VirtualTextureFeedback::Encode(1u, 1u, 2u), // valid coarsest
        VirtualTextureFeedback::Encode(4u, 0u, 2u), // out of bounds
        0u,                                          // missing valid bit
        VirtualTextureFeedback::Encode(0u, 0u, 3u), // out of range mip
        VirtualTextureFeedback::Encode(1u, 0u, 1u,
            VirtualTextureFeedbackStatus::Fallback), // discarded status
        VirtualTextureFeedback::Encode(2u, 0u, 1u), // valid mid mip
        VirtualTextureFeedback::Encode(0u, 1u, 1u)  // valid mid mip
    };
    const VirtualTextureFeedbackResult result =
        feedback.Parse(raw.data(), raw.size());

    EXPECT_EQ(result.RawEntries, 9u);
    EXPECT_EQ(result.ValidEntries, 8u);
    EXPECT_EQ(result.InvalidEntries, 3u);
    EXPECT_EQ(result.DiscardedStatusEntries, 1u);
    EXPECT_EQ(result.UniqueEntries, 4u);
    ASSERT_EQ(result.Requests.size(), 4u);
    // Coarsest mip first, then finer mips sorted by (Y, X).
    EXPECT_EQ(result.Requests[0u], (VirtualPageKey{ 2u, 1u, 1u }));
    EXPECT_EQ(result.Requests[1u], (VirtualPageKey{ 1u, 2u, 0u }));
    EXPECT_EQ(result.Requests[2u], (VirtualPageKey{ 1u, 0u, 1u }));
    EXPECT_EQ(result.Requests[3u], (VirtualPageKey{ 0u, 3u, 2u }));
}

TEST(Stage12VirtualTexture, FeedbackMergeUniqueKeepsSortedUnion)
{
    const std::vector<VirtualPageKey> a = {
        { 2u, 0u, 0u }, { 1u, 2u, 0u }, { 0u, 1u, 0u }
    };
    const std::vector<VirtualPageKey> b = {
        { 2u, 0u, 0u }, { 1u, 0u, 1u }
    };
    const auto merged = VirtualTextureFeedback::MergeUnique(a, b);
    ASSERT_EQ(merged.size(), 4u);
    EXPECT_EQ(merged[0u], (VirtualPageKey{ 2u, 0u, 0u }));
    EXPECT_EQ(merged[1u], (VirtualPageKey{ 1u, 2u, 0u }));
    EXPECT_EQ(merged[2u], (VirtualPageKey{ 1u, 0u, 1u }));
    EXPECT_EQ(merged[3u], (VirtualPageKey{ 0u, 1u, 0u }));
}

TEST(Stage12VirtualTexture, UpdateFromFeedbackRespectsPerFrameLoadBudget)
{
    VirtualTextureSystem system;
    const VirtualTextureConfig config = MakeConfig(16u, 2u);
    ASSERT_TRUE(system.Initialize(config, true));

    std::vector<uint32_t> raw;
    for (uint32_t y = 0; y < 4u; ++y)
    {
        for (uint32_t x = 0; x < 4u; ++x)
        {
            raw.push_back(VirtualTextureFeedback::Encode(x, y, 1u));
        }
    }

    const auto first = system.UpdateFromFeedback(raw.data(), raw.size());
    ASSERT_EQ(first.size(), 2u);
    EXPECT_EQ(system.GetStats().ResidentPages, 2u);
    EXPECT_EQ(first[0u].Key, (VirtualPageKey{ 1u, 0u, 0u }));
    EXPECT_EQ(first[0u].PageTableIndex,
              system.GetPageTable().PageTableIndex(first[0u].Key));

    const auto second = system.UpdateFromFeedback(nullptr, 0u);
    ASSERT_EQ(second.size(), 2u);
    EXPECT_EQ(system.GetStats().ResidentPages, 4u);

    const auto third = system.UpdateFromFeedback(nullptr, 0u);
    EXPECT_EQ(third.size(), 2u);
    EXPECT_EQ(system.GetStats().ResidentPages, 6u);

    const auto fourth = system.UpdateFromFeedback(nullptr, 0u);
    EXPECT_EQ(fourth.size(), 2u);
    EXPECT_EQ(system.GetStats().ResidentPages, 8u);

    // 16 total requests / 2 per frame = 8 frames, then the queue drains.
    for (uint32_t frame = 0; frame < 4u; ++frame)
    {
        EXPECT_EQ(system.UpdateFromFeedback(nullptr, 0u).size(), 2u);
    }
    EXPECT_EQ(system.GetStats().ResidentPages, 16u);
    EXPECT_EQ(system.UpdateFromFeedback(nullptr, 0u).size(), 0u);
    EXPECT_EQ(system.GetStats().FeedbackUniqueRequests, 16u);
}

TEST(Stage12VirtualTexture, ResolveUvUsesCoarserResidentMipAndLocalCoordinates)
{
    VirtualTextureSystem system;
    ASSERT_TRUE(system.Initialize(MakeConfig(8u), true));

    const uint32_t rootRequest = VirtualTextureFeedback::Encode(0u, 0u, 2u);
    const auto rootUploads = system.UpdateFromFeedback(&rootRequest, 1u);
    ASSERT_EQ(rootUploads.size(), 1u);

    const VirtualTextureSample parentHit = system.ResolveUV(0.25f, 0.25f, 0u);
    EXPECT_TRUE(parentHit.Valid);
    EXPECT_TRUE(parentHit.UsedCoarserMip);
    EXPECT_EQ(parentHit.MipLevel, 2u);
    EXPECT_EQ(parentHit.PhysicalSlot, rootUploads[0u].PhysicalSlot);
    EXPECT_NEAR(parentHit.LocalU, 0.5f, 1e-5f);
    EXPECT_NEAR(parentHit.LocalV, 0.5f, 1e-5f);

    const uint32_t fineRequest = VirtualTextureFeedback::Encode(5u, 3u, 0u);
    const auto fineUploads = system.UpdateFromFeedback(&fineRequest, 1u);
    ASSERT_EQ(fineUploads.size(), 1u);
    // 8 pages per axis at mip 0; page (5,3) covers U in [5/8, 6/8).
    const VirtualTextureSample fineHit = system.ResolveUV(5.75f / 8.0f, 3.25f / 8.0f, 0u);
    EXPECT_TRUE(fineHit.Valid);
    EXPECT_FALSE(fineHit.UsedCoarserMip);
    EXPECT_EQ(fineHit.MipLevel, 0u);
    EXPECT_NEAR(fineHit.LocalU, 0.75f, 1e-5f);
    EXPECT_NEAR(fineHit.LocalV, 0.25f, 1e-5f);
    // No resident ancestor for the opposite quadrant => ordinary fallback.
    EXPECT_FALSE(system.ResolveUV(0.9f, 0.9f, 0u).Valid);
    EXPECT_EQ(system.GetStats().FallbackSamples, 1u);
}

TEST(Stage12VirtualTexture, ForcedEvictionRequeuesEvictedPages)
{
    VirtualTextureSystem system;
    ASSERT_TRUE(system.Initialize(MakeConfig(2u, 1u), true));

    const std::array<uint32_t, 3> requests = {
        VirtualTextureFeedback::Encode(0u, 0u, 2u),
        VirtualTextureFeedback::Encode(1u, 0u, 2u),
        VirtualTextureFeedback::Encode(0u, 1u, 2u)
    };
    const auto first = system.UpdateFromFeedback(requests.data(), requests.size());
    ASSERT_EQ(first.size(), 1u);
    const auto second = system.UpdateFromFeedback(nullptr, 0u);
    ASSERT_EQ(second.size(), 1u);
    EXPECT_EQ(system.GetStats().ResidentPages, 2u);

    // Third page evicts the LRU page (first request) and must be re-queued.
    const auto third = system.UpdateFromFeedback(nullptr, 0u);
    ASSERT_EQ(third.size(), 1u);
    EXPECT_EQ(third[0u].Key, (VirtualPageKey{ 2u, 0u, 1u }));
    EXPECT_EQ(system.GetStats().ResidentPages, 2u);
    EXPECT_GT(system.GetStats().Evictions, 0u);

    // A subsequent frame loads the re-queued evicted page again.
    const auto fourth = system.UpdateFromFeedback(nullptr, 0u);
    ASSERT_EQ(fourth.size(), 1u);
    EXPECT_EQ(fourth[0u].Key, first[0u].Key);
}

TEST(Stage12VirtualTexture, DegradedPathsNeverMapPagesAndReportFallbackReason)
{
    VirtualTextureSystem disabled;
    ASSERT_TRUE(disabled.Initialize(MakeConfig(), false));
    EXPECT_FALSE(disabled.IsActive());
    EXPECT_EQ(disabled.GetFallbackReason(),
              Aether::Renderer::VirtualTextureFallbackReason::DisabledByConfig);
    const uint32_t request = VirtualTextureFeedback::Encode(0u, 0u, 2u);
    EXPECT_TRUE(disabled.UpdateFromFeedback(&request, 1u).empty());
    EXPECT_FALSE(disabled.ResolveUV(0.5f, 0.5f, 0u).Valid);
    EXPECT_EQ(disabled.GetStats().ResidentPages, 0u);

    VirtualTextureSystem unsupported;
    ASSERT_TRUE(unsupported.Initialize(MakeConfig(), true));
    unsupported.DisableWithFallback(
        Aether::Renderer::VirtualTextureFallbackReason::UnsupportedDevice);
    EXPECT_FALSE(unsupported.IsActive());
    EXPECT_EQ(unsupported.GetFallbackReason(),
              Aether::Renderer::VirtualTextureFallbackReason::UnsupportedDevice);
    EXPECT_TRUE(unsupported.UpdateFromFeedback(&request, 1u).empty());
    EXPECT_FALSE(unsupported.ResolveUV(0.5f, 0.5f, 2u).Valid);

    VirtualTextureSystem invalid;
    VirtualTextureConfig broken = MakeConfig();
    broken.PageSize = 100u; // non power of two
    EXPECT_FALSE(invalid.Initialize(broken, true));
    EXPECT_FALSE(invalid.IsActive());
    EXPECT_EQ(invalid.GetFallbackReason(),
              Aether::Renderer::VirtualTextureFallbackReason::InvalidConfig);

    VirtualTextureDeviceCaps emptyCaps{};
    EXPECT_FALSE(emptyCaps.SupportsVrsTier1());
    EXPECT_FALSE(emptyCaps.SupportsVrsTier2());
    EXPECT_FALSE(emptyCaps.SupportsSamplerFeedback());
}

TEST(Stage12VirtualTexture, GameConfigDefaultsAreOptInAndSerializeRoundTrip)
{
    GameConfig config;
    EXPECT_FALSE(config.Render.VirtualTextureEnabled);
    EXPECT_FALSE(config.Render.VrsEnabled);
    EXPECT_FALSE(config.Render.VirtualTextureForceSoftwareFeedback);
    EXPECT_EQ(config.Render.VrsQuality, 0u);

    JsonValue root = config.ToJson();
    GameConfig roundTrip;
    roundTrip.Load(root);
    EXPECT_FALSE(roundTrip.Render.VirtualTextureEnabled);
    EXPECT_FALSE(roundTrip.Render.VrsEnabled);

    const char* enabledJson = R"({
        "render": {
            "virtualTexture": true,
            "vrs": true,
            "virtualTexturePageSize": 256,
            "virtualTexturePhysicalPageCount": 32,
            "virtualTextureRootPageCount": 8,
            "virtualTextureMipCount": 5,
            "virtualTextureMaxLoadsPerFrame": 6,
            "virtualTextureMaxEvictionsPerFrame": 3,
            "virtualTextureFeedbackWidth": 128,
            "virtualTextureFeedbackHeight": 64,
            "virtualTextureForceSoftwareFeedback": true,
            "vrsQuality": 2
        }
    })";
    JsonValue parsed;
    std::string parseError;
    ASSERT_TRUE(JsonValue::Parse(enabledJson, parsed, parseError)) << parseError;
    GameConfig optIn;
    optIn.Load(parsed);
    EXPECT_TRUE(optIn.Render.VirtualTextureEnabled);
    EXPECT_TRUE(optIn.Render.VrsEnabled);
    EXPECT_EQ(optIn.Render.VirtualTexturePageSize, 256u);
    EXPECT_EQ(optIn.Render.VirtualTexturePhysicalPageCount, 32u);
    EXPECT_EQ(optIn.Render.VirtualTextureRootPageCount, 8u);
    EXPECT_EQ(optIn.Render.VirtualTextureMipCount, 5u);
    EXPECT_EQ(optIn.Render.VirtualTextureMaxLoadsPerFrame, 6u);
    EXPECT_EQ(optIn.Render.VirtualTextureMaxEvictionsPerFrame, 3u);
    EXPECT_EQ(optIn.Render.VirtualTextureFeedbackWidth, 128u);
    EXPECT_EQ(optIn.Render.VirtualTextureFeedbackHeight, 64u);
    EXPECT_TRUE(optIn.Render.VirtualTextureForceSoftwareFeedback);
    EXPECT_EQ(optIn.Render.VrsQuality, 2u);

    EXPECT_TRUE(optIn.ApplyCommandLineOverrides(
        "--virtualTexture=0 --vrs=false --vrsQuality=1"));
    EXPECT_FALSE(optIn.Render.VirtualTextureEnabled);
    EXPECT_FALSE(optIn.Render.VrsEnabled);
    EXPECT_EQ(optIn.Render.VrsQuality, 1u);
}

} // namespace
