// Copyright Epic Games, Inc. All Rights Reserved.

#include <ts/ts_types.h>
#include "carbon/common/Log.h"

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

TextureModelParams::TextureModelParams(const JsonElement& j)
{
    // resolution = j["resolution"].Get<int>();
    resolution_LF = j["resolution_LF"].Get<int>();
    color_space = j["color_space"].Get<std::string>();
    sl_model_type = j["sl_model_type"].Get<std::string>();
    n_HF_index = j["n_characters"].Get<int>();
    sigma = j["sigma"].Get<int>();
    v_ui_axis_transform = j["v_ui_axis_transform"].Get<int>();
    max_RGB_distance = j["max_RGB_distance"].Get<float>();

    // Parse texture type as string
    std::map<std::string, int> temp_texture_type_str = j["n_textures_of_type_per_chr"].Get<std::map<std::string, int>>();
    for (auto ntextures_of_type : temp_texture_type_str)
    {
        n_textures_of_type_per_chr.emplace(TextureModelParams::TextureStrToTextureType(ntextures_of_type.first), ntextures_of_type.second);
    }
}

const char* TextureModelParams::TextureTypeToStr(TextureType texture_type)
{
    // Order should match TextureType enum
    constexpr const char* texture_type_str_map[] = { "albedo", "normal", "cavity" };

    return texture_type_str_map[static_cast<uint8_t>(texture_type)];
}

const char* TextureModelParams::FrequencyToStr(Frequency frequency)
{
    // Order should match Frequency enum
    constexpr const char* frequency_str_map[] = { "LF", "HF" };

    return frequency_str_map[static_cast<uint8_t>(frequency)];
}

TextureType TextureModelParams::TextureStrToTextureType(const std::string& texture_str)
{
    if (texture_str == "albedo")
        return TextureType::ALBEDO;
    if (texture_str == "normal")
        return TextureType::NORMAL;
    if (texture_str == "cavity")
        return TextureType::CAVITY;

    LOG_ERROR("Unknown texture type");
    return TextureType::ALBEDO;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)