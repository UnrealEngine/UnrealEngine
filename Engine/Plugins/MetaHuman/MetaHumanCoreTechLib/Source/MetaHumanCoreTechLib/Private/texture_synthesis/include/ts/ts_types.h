// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include <carbon/common/Defs.h>
#include <carbon/io/JsonIO.h>
#include <string>
#include <map>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

enum Data_Type : uint8_t
{
    LF_model = 0,
    pca_mu,
    pca_S,
    pca_T,
    pca_V,
    v_to_v_ui_map,

	Count,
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
    // int resolution;
    int resolution_LF;
    std::string color_space;
    std::string sl_model_type;
    int n_HF_index;
    int sigma;
    std::map<TextureType, int> n_textures_of_type_per_chr;
    int v_ui_axis_transform;
    float max_RGB_distance;

    TextureModelParams(const JsonElement& j);
    TextureModelParams() {}
    bool IsValidTextureType(const std::string& texture_type) const;

    static constexpr TextureType ALL_TEXTURE_TYPES[3] = { TextureType::ALBEDO, TextureType::NORMAL, TextureType::CAVITY }; 
    static const char* TextureTypeToStr(TextureType texture_type);
    static const char* FrequencyToStr(Frequency frequency);
    static TextureType TextureStrToTextureType(const std::string& texture_str);
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
