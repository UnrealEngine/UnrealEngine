// Copyright Epic Games, Inc. All Rights Reserved.

#include <filesystem>
#include <ts/utils/ts_utils.h>
#include <ts/ResizeHelper.h>
#include <carbon/Math.h>
#include <carbon/io/Utils.h>
#include <carbon/utils/Timer.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

namespace detail
{
using ImageType = Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>;
using ImageTypeUint8 = Eigen::Matrix<uint8_t, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>;

ImageType ResizeImage(const ImageType& image, const int new_size, const Eigen::Vector3f& offset, TaskThreadPool* threadPool)
{
    if (image.cols() == new_size && offset == Eigen::Vector3f::Zero())
    {
        return image;
    }
    return ResizeImageCubic3f(image, new_size, new_size, offset, threadPool);
}

ImageType ModelDataToImageType(const Model_Data& model_data,
                               const std::pair<Eigen::Vector3f, Eigen::Vector3f>& range,
                               TITAN_NAMESPACE::TaskThreadPool* task_thread_pool)
{
    CARBON_ASSERT(model_data.word_size() == 1 || model_data.word_size() == 2, "Incorrect word size");
    if (model_data.word_size() == 1)
        return detail::UintToFp<uint8_t>(model_data.data<uint8_t>(), model_data.cols(), range, task_thread_pool);
    else
        return detail::UintToFp<uint16_t>(model_data.data<uint8_t>(), model_data.cols(), range, task_thread_pool);
}

bool LoadTSParams(const std::string& ts_params_path, 
                  TextureModelParams& model_params,
                  std::vector<CharacterParams>& characters_params)
{   
    if (!std::filesystem::exists(ts_params_path)) {
        return false;
    }
    const JsonElement ts_params_json = ReadJson(ReadFile(ts_params_path));

    // TextureModel parameters
    const JsonElement& model_json = ts_params_json["model"];
    model_params = TextureModelParams(model_json);
    const int n_characters = model_params.n_HF_index;

    // Characters parameters
    const JsonElement& characters_json = ts_params_json["characters"];
    characters_params.clear();
    characters_params.reserve(n_characters);
    for (int chr_i = 0; chr_i < n_characters; ++chr_i)
    {
        const std::string chr_str = "chr_" + zfill(std::to_string(chr_i + 1), 4);
        const JsonElement& chr_json = characters_json[chr_str];
        characters_params.push_back(CharacterParams(chr_json));
    }
    return true;
}

float Interpolate(const std::array<float, 2>& extremes, const float x)
{
    return (1.0f - x) * extremes[0] + x * extremes[1];
}

float InterpolatePiecewise(const std::array<float, 2>& extremes, const float x, const float v_ui_chr_0, const float param_baseline)
{
    if (AreFloatsEqual(x, v_ui_chr_0))
    {
        return param_baseline;
    }
    else if (AreFloatsEqual(x, 0.0f))
    {
        return extremes[0];
    }
    else if (AreFloatsEqual(x, 1.0f))
    {
        return extremes[1];
    }
    else if (x < v_ui_chr_0)
    {
        const std::array<float, 2> _extremes {extremes[0], param_baseline};
        const float _x = x / v_ui_chr_0;
        return Interpolate(_extremes, _x);
    }
    else
    {
        const std::array<float, 2> _extremes {param_baseline, extremes[1]};
        const float _x = (x - v_ui_chr_0) / (1.0f - v_ui_chr_0);
        return Interpolate(_extremes, _x);
    }
}

std::string zfill(const std::string& input, size_t width)
{
    if (input.length() >= width) {
        return input;
    }
    return std::string(width - input.length(), '0') + input;
}

bool AreFloatsEqual(const float a, const float b) { 
    return std::fabs(a - b) < std::numeric_limits<float>::epsilon();
}

} // namespace detail

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
