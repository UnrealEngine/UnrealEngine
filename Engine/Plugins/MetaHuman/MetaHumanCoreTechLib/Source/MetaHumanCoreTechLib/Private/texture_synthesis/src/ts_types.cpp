// Copyright Epic Games, Inc. All Rights Reserved.

#include <ts/ts_types.h>
#include "carbon/common/Log.h"

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

TextureModelParams::TextureModelParams(const JsonElement& j)
{
    ts_model_version = j["ts_model_version"].Get<std::string>();
    resolution_LF = j["resolution_LF"].Get<int>();
    n_HF_index = j["n_characters"].Get<int>();
    v_ui_axis_transform = j["v_ui_axis_transform"].Get<int>();

    // Parse texture type as string
    std::map<std::string, int> temp_texture_type_str = j["n_textures_of_type_per_chr"].Get<std::map<std::string, int>>();
    for (auto ntextures_of_type : temp_texture_type_str)
    {
        n_textures_of_type_per_chr.emplace(TextureModelParams::TextureStrToTextureType(ntextures_of_type.first), ntextures_of_type.second);
    }

    std::vector<std::string> v0_range_str = j["v0_range"].Get<std::vector<std::string>>();
    v0_range_min = std::stof(v0_range_str[0]);
    v0_range_max = std::stof(v0_range_str[1]);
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

CalibrationParams::CalibrationParams(const JsonElement& j)
{
    alpha_L = { j["alpha_L"][0].Get<float>(), j["alpha_L"][1].Get<float>() };
    alpha_H = { j["alpha_H"][0].Get<float>(), j["alpha_H"][1].Get<float>() };
    alpha_h_redness = { j["alpha_h_redness"][0].Get<float>(), j["alpha_h_redness"][1].Get<float>() };
    alpha_s_satu = { j["alpha_s_satu"][0].Get<float>(), j["alpha_s_satu"][1].Get<float>() };
    LF_yellow_offset = { j["LF_yellow_offset"][0].Get<float>(), j["LF_yellow_offset"][1].Get<float>() };
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)