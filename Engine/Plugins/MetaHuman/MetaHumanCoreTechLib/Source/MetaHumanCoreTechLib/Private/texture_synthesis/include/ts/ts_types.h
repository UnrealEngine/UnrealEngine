// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include <carbon/common/Defs.h>
#include <carbon/io/JsonIO.h>
#include <string>
#include <map>
#include <vector>
#include <array>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

enum Data_Type : uint8_t
{
    LF_model = 0,
    pca_mu,
    pca_S,
    pca_T,
    v1_ranges,
    yellow_mask,
    Count
};

enum TextureType : uint8_t
{
    ALBEDO = 0,
    NORMAL = 1,
    CAVITY = 2
};

enum Frequency : uint8_t
{
    LF = 0,
    HF = 1
};

struct TextureModelParams
{
    std::string ts_model_version;
    int resolution_LF;
    int n_HF_index;
    std::map<TextureType, int> n_textures_of_type_per_chr;
    int v_ui_axis_transform;
    float v0_range_min;
    float v0_range_max;

    TextureModelParams(const JsonElement& j);
    TextureModelParams() {}

    static constexpr TextureType ALL_TEXTURE_TYPES[3] = { TextureType::ALBEDO, TextureType::NORMAL, TextureType::CAVITY }; 
    static const char* TextureTypeToStr(TextureType texture_type);
    static const char* FrequencyToStr(Frequency frequency);
    static TextureType TextureStrToTextureType(const std::string& texture_str);
};

struct CalibrationParams
{
    std::array<float, 2> alpha_L;
    std::array<float, 2> alpha_H;
    std::array<float, 2> alpha_h_redness;
    std::array<float, 2> alpha_s_satu;
    std::array<float, 2> LF_yellow_offset;

    CalibrationParams(const JsonElement& j);
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
