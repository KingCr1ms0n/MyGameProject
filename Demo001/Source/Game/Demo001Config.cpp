#include "Demo001Config.h"

#include <charconv>
#include <string_view>
#include <system_error>

namespace Aether::Demo001
{

namespace
{

bool ParseFloat(std::string_view text, float& out)
{
    if (text.empty())
    {
        return false;
    }
    const char* const begin = text.data();
    const char* const end = begin + text.size();
    const auto result = std::from_chars(begin, end, out);
    return result.ec == std::errc{} && result.ptr == end;
}

bool ParseSpawn(std::string_view value, Math::Vector3& out)
{
    float coords[3]{};
    std::size_t start = 0;
    for (int i = 0; i < 3; ++i)
    {
        const std::size_t comma = value.find(',', start);
        const std::size_t count = comma == std::string_view::npos
            ? std::string_view::npos : comma - start;
        if (!ParseFloat(value.substr(start, count), coords[i]))
        {
            return false;
        }
        if (comma == std::string_view::npos)
        {
            if (i == 2) // Exactly three comma-separated floats.
            {
                out = { coords[0], coords[1], coords[2] };
                return true;
            }
            return false;
        }
        start = comma + 1;
    }
    return false; // More than three components.
}

bool ParseBool(std::string_view value)
{
    return !(value == "0" || value == "false" || value == "FALSE" || value == "off");
}

} // namespace

Demo001Config Demo001Config::FromCommandLine(int argc, char** argv)
{
    Demo001Config config;
    for (int i = 0; i < argc; ++i)
    {
        if (!argv[i])
        {
            continue;
        }
        const std::string_view arg(argv[i]);
        if (arg == "--character")
        {
            config.StartInCharacterMode = true;
            continue;
        }
        if (arg == "--no-save")
        {
            config.NoSave = true;
            continue;
        }
        constexpr std::string_view kSpawn = "--spawn=";
        constexpr std::string_view kCharacter = "--character=";
        constexpr std::string_view kScene = "--scene=";
        constexpr std::string_view kSaveSlot = "--save-slot=";

        if (arg.starts_with(kSpawn))
        {
            Math::Vector3 spawn;
            if (ParseSpawn(arg.substr(kSpawn.size()), spawn))
            {
                config.SpawnFeetPosition = spawn;
            }
        }
        else if (arg.starts_with(kCharacter))
        {
            config.StartInCharacterMode = ParseBool(arg.substr(kCharacter.size()));
        }
        else if (arg.starts_with(kScene))
        {
            const std::string_view value = arg.substr(kScene.size());
            if (!value.empty())
            {
                config.ScenePath = std::string(value);
            }
        }
        else if (arg.starts_with(kSaveSlot))
        {
            const std::string_view value = arg.substr(kSaveSlot.size());
            if (!value.empty())
            {
                config.SaveSlot = std::string(value);
            }
        }
    }
    return config;
}

} // namespace Aether::Demo001
