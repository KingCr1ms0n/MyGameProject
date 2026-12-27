#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Audio/AudioDevice.h"
#include "Audio/AudioSource.h"
#include "Audio/AudioSystem.h"
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/AudioSourceComponent.h"
#include "Scene/Component/TransformComponent.h"

namespace
{

std::string WriteTestWav(const std::string& name, float seconds = 0.25f)
{
    std::filesystem::path dir = AETHER_TEST_TEMP_DIR;
    // Always under the F: drive build tree, never C: temp.
    std::filesystem::create_directories(dir);
    const std::filesystem::path path = dir / name;

    const uint32_t sampleRate = 48000;
    const uint32_t sampleCount = static_cast<uint32_t>(sampleRate * seconds);
    const uint32_t dataBytes = sampleCount * 2; // mono 16-bit PCM

    std::vector<uint8_t> bytes(44 + dataBytes, 0);
    auto write32 = [&](std::size_t offset, uint32_t value)
    {
        bytes[offset + 0] = static_cast<uint8_t>(value & 0xFF);
        bytes[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
        bytes[offset + 2] = static_cast<uint8_t>((value >> 16) & 0xFF);
        bytes[offset + 3] = static_cast<uint8_t>((value >> 24) & 0xFF);
    };
    auto write16 = [&](std::size_t offset, uint16_t value)
    {
        bytes[offset + 0] = static_cast<uint8_t>(value & 0xFF);
        bytes[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
    };
    const char* riff = "RIFF";
    const char* wave = "WAVE";
    const char* fmt = "fmt ";
    const char* data = "data";
    for (uint32_t i = 0; i < 4; ++i)
    {
        bytes[i] = static_cast<uint8_t>(riff[i]);
        bytes[8 + i] = static_cast<uint8_t>(wave[i]);
        bytes[12 + i] = static_cast<uint8_t>(fmt[i]);
        bytes[36 + i] = static_cast<uint8_t>(data[i]);
    }
    write32(4, 36 + dataBytes);
    write32(16, 16);
    write16(20, 1); // PCM
    write16(22, 1); // mono
    write32(24, sampleRate);
    write32(28, sampleRate * 2);
    write16(32, 2);
    write16(34, 16);
    write32(40, dataBytes);
    for (uint32_t i = 0; i < sampleCount; ++i)
    {
        const float amplitude = std::sin(2.0f * 3.14159265f * 440.0f * i / sampleRate) * 8000.0f;
        const int16_t sample = static_cast<int16_t>(amplitude);
        write16(44 + i * 2, static_cast<uint16_t>(sample));
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    return path.string();
}

TEST(Stage8AudioTests, DeviceInitializesWithListenerAndVolume)
{
    Aether::Audio::AudioDevice device;
    ASSERT_TRUE(device.Initialize("Stage8Test"));
    EXPECT_TRUE(device.IsInitialized());
    device.SetMasterVolume(0.5f);
    EXPECT_FLOAT_EQ(device.GetMasterVolume(), 0.5f);
    device.SetListener({ 1.0f, 2.0f, 3.0f }, { 0.0f, 0.0f, 1.0f });
    EXPECT_FLOAT_EQ(device.GetListenerPosition().X, 1.0f);
    EXPECT_FLOAT_EQ(device.GetListenerForward().Z, 1.0f);
    device.Shutdown();
    EXPECT_FALSE(device.IsInitialized());
}

TEST(Stage8AudioTests, SpatializedSourceAttenuatesWithDistance)
{
    const std::string wav = WriteTestWav("stage8_spatial_tone.wav");
    Aether::Audio::AudioDevice device;
    ASSERT_TRUE(device.Initialize("Stage8Test"));
    Aether::Audio::AudioSourceDesc desc;
    desc.Spatialization = true;
    desc.Model = Aether::Audio::AttenuationModel::Inverse;
    desc.MinDistance = 1.0f;
    desc.MaxDistance = 20.0f;
    desc.Rolloff = 1.5f;
    desc.Loop = true;

    Aether::Audio::AudioSource source;
    ASSERT_TRUE(source.Initialize(device, wav, desc));
    EXPECT_FALSE(source.IsPlaying());
    source.Play();
    EXPECT_TRUE(source.IsPlaying());

    const float nearGain = source.ComputeDistanceAttenuation(2.0f);
    const float midGain = source.ComputeDistanceAttenuation(6.0f);
    const float farGain = source.ComputeDistanceAttenuation(15.0f);
    EXPECT_GT(nearGain, midGain);
    EXPECT_GT(midGain, farGain);
    EXPECT_FLOAT_EQ(source.ComputeDistanceAttenuation(0.5f), 1.0f);
    EXPECT_FLOAT_EQ(source.ComputeDistanceAttenuation(40.0f), 0.0f);

    source.SetPosition({ 3.0f, 1.0f, -2.0f });
    EXPECT_FLOAT_EQ(source.GetDesc().Position.X, 3.0f);
    source.SetCone(30.0f, 60.0f);
    EXPECT_FLOAT_EQ(source.GetDesc().OuterConeAngle, 60.0f);
    source.SetLooping(false);
    EXPECT_FALSE(source.GetDesc().Loop);
    source.Stop();
    EXPECT_FALSE(source.IsPlaying());
    source.Shutdown();
    device.Shutdown();
}

TEST(Stage8AudioTests, AudioSystemSyncsWorldListenerAndEmitterTransforms)
{
    const std::string wav = WriteTestWav("stage8_world_tone.wav");
    Aether::Scene::World world;
    auto listener = world.CreateEntity("Listener");
    auto& listenerTransform = world.AddComponent<Aether::Scene::TransformComponent>(listener.GetId());
    listenerTransform.Position = { 0.0f, 1.7f, 0.0f };
    listenerTransform.RefreshLocal();
    world.AddComponent<Aether::Scene::AudioListenerComponent>(listener.GetId());

    auto emitter = world.CreateEntity("Fountain");
    auto& emitterTransform = world.AddComponent<Aether::Scene::TransformComponent>(emitter.GetId());
    emitterTransform.Position = { 4.0f, 0.0f, 2.0f };
    emitterTransform.RefreshLocal();
    Aether::Scene::AudioSourceComponent component;
    component.AudioPath = wav;
    component.AutoPlay = true;
    component.Loop = true;
    world.AddComponent<Aether::Scene::AudioSourceComponent>(emitter.GetId(), component);

    Aether::Audio::AudioSystem system;
    ASSERT_TRUE(system.Initialize());
    system.SyncWorld(world, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f });
    EXPECT_FLOAT_EQ(system.GetDevice().GetListenerPosition().Y, 1.7f);
    EXPECT_EQ(system.GetSourceCount(), 1u);
    const auto* source = system.GetSource(emitter.GetId());
    ASSERT_NE(source, nullptr);
    EXPECT_FLOAT_EQ(source->GetDesc().Position.X, 4.0f);
    EXPECT_FLOAT_EQ(source->GetDesc().Position.Z, 2.0f);
    system.Shutdown();
}

} // namespace
