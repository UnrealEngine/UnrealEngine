// Copyright Epic Games, Inc. All Rights Reserved.

#include <ts/texture_model.h>
#include <ts/utils/ts_utils.h>
#include <ts/ResizeHelper.h>



#if defined(TS_SSE_SUPPORT_RESIZE)
#define TS_SSE_SUPPORT_TS_MODEL
#endif // TS_SSE_SUPPORT

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

TextureModel::TextureModel(const TextureModelParams& params)
    : m_params(params)
{}

bool TextureModel::Load(IModel_Data_Provider& modelDataProvider)
{ 
    // v_to_vui_map
    m_vToVuiMap = detail::ModelDataToEigenMap<float>(modelDataProvider.load(Data_Type::v_to_v_ui_map));
    
    // SL Model
    m_slModel = SLModel(m_params);
    m_slModel.Load(modelDataProvider);

    return IsValid();
}

bool TextureModel::IsValid() const
{
    if (!m_slModel.is_valid())
    {
        LOG_ERROR("SL model is invalid");
        return false;
    }
    return true;
}

bool TextureModel::DirectSelection(Eigen::Vector4<uint8_t>* const out_data,
                                   const SynthesizeParams& params,
                                   IModel_Data_Provider& modelDataProvider,
                                   TITAN_NAMESPACE::TaskThreadPool* task_thread_pool) const
{
    // Direct selection must not be used for albedos
    if (params.texture_type == TextureType::ALBEDO)
        return false;

    Model_Data data = modelDataProvider.load(params.texture_type, Frequency::HF, params.map_id, params.HF_index);
    const int resolution_HF = data.cols();

    CARBON_ASSERT(resolution_HF == params.resolution, "Incorrect model resolution");

    Model_Data neutralModelData = data;
    if (params.map_id > 0)
    {
        neutralModelData = modelDataProvider.load(params.texture_type, Frequency::HF, /*map_i=*/0, params.HF_index);
    }

    // NEUTRAL
    ImageType texture = detail::ModelDataToImageType(neutralModelData);

    // If an animated map is requested, add delta
    if (params.map_id > 0)
    {
        // Load the animated delta
        ImageType HF_delta = detail::ModelDataToImageType(data);

        // Complete ANIMATED MAP: Add delta
        auto animated_synthesis = [&](int start, int end) {
            for (int r = start; r < end; ++r) {
                for (int c = 0; c < resolution_HF; ++c) {
                    texture(r, c) += HF_delta(r, c);
                }
            }
        };
        if (task_thread_pool) task_thread_pool->AddTaskRangeAndWait(resolution_HF, animated_synthesis);
        else animated_synthesis(0, resolution_HF);
    }

    // Clip, set range, and copy to output
    Eigen::Map<Eigen::Matrix<Eigen::Vector4<uint8_t>, -1, -1, Eigen::RowMajor>> texture_BGRA(out_data, resolution_HF, resolution_HF);
    auto finalize_synthesis = [&](int start, int end) {
        for (int r = start; r < end; ++r) {
            for (int c = 0; c < resolution_HF; ++c) {
                Eigen::Vector3f value = (texture(r, c).array()).min(1.0f).max(0.0f) * 255.0f;
                texture_BGRA(r, c)[0] = static_cast<uint8_t>(value[2]);
                texture_BGRA(r, c)[1] = static_cast<uint8_t>(value[1]);
                texture_BGRA(r, c)[2] = static_cast<uint8_t>(value[0]);
                texture_BGRA(r, c)[3] = static_cast<uint8_t>(255);
            }
        }
    };
    if (task_thread_pool) task_thread_pool->AddTaskRangeAndWait(resolution_HF, finalize_synthesis);
    else finalize_synthesis(0, resolution_HF);

    return true;
}

bool TextureModel::Synthesize(Eigen::Vector4<uint8_t>* const out_data,
                              const SynthesizeParams& params,
                              IModel_Data_Provider& modelDataProvider,
                              TITAN_NAMESPACE::TaskThreadPool* task_thread_pool) const
{
    // Synthesis is for albedo maps only
    if (params.texture_type != TextureType::ALBEDO)
        return false;

    // load data
    Model_Data modelData = modelDataProvider.load(params.texture_type, Frequency::HF, params.map_id, params.HF_index);
    Model_Data modelDataLF = modelDataProvider.load(params.texture_type, Frequency::LF, params.map_id, params.HF_index);
    Model_Data neutralModelData = modelData;
    Model_Data neutralModelDataLF = modelDataLF;
    if (params.map_id > 0)
    {
        neutralModelData = modelDataProvider.load(params.texture_type, Frequency::HF, /*map_i=*/0, params.HF_index);
        neutralModelDataLF = modelDataProvider.load(params.texture_type, Frequency::LF, /*map_i=*/0, params.HF_index);
    }

    // temporary images (should be preallocated for better performance)
    ImageType L_0;
    ImageType L_1;
    ImageType LF_complement;
    ImageType LF_texture;
    ImageType texture;
    ImageType HF_neutral;
    ImageType LF_delta;
    ImageType HF_delta;
    ImageType LF_delta_upscaled;

    // v
    const Vector2 v = VuiToV(params.v_ui);
    const Vector2 v_chr = m_slModel.coeff_all().col(params.HF_index);

    // Calculate alpha_S, if required
    float alpha_S = params.alpha_S; 
    if (alpha_S == -1.0f)
    {
        const Vector3 skin_tone_chr = m_slModel.skin_tone(v_chr);
        const Vector3 skin_tone = m_slModel.skin_tone(v);

        // Just a reasonable interpolation value for now
        alpha_S = (skin_tone - skin_tone_chr).norm() / MaxRGBDistance();
    }

    // Parameters
    const float beta_L = 1.0f - alpha_S + alpha_S * params.alpha_L; // (1.0f - alpha_S) * 1.0f + alpha_S * alpha_L
    const float beta_H = 1.0f - alpha_S + alpha_S * params.alpha_H; // (1.0f - alpha_S) * 1.0f + alpha_S * alpha_H
    const int resolution_HF = neutralModelData.cols();
    const int resolution_LF = neutralModelDataLF.cols();

    CARBON_ASSERT(resolution_HF == params.resolution, "Incorrect model resolution");

    // Load LF data
    L_0 = m_slModel.synthesize_neutral_LF(v_chr);
    L_1 = m_slModel.synthesize_neutral_LF(v);
    // auto neutralModelDataLF_map_transposed = neutralModelDataLF_map.transpose();
    LF_complement = detail::ModelDataToImageType(neutralModelDataLF);

    // LF synthesis
    LF_texture.resize(resolution_LF, resolution_LF);
    auto LF_synthesis = [&](int start, int end) {
        for (int r = start; r < end; ++r) {
            for (int c = 0; c < resolution_LF; ++c) {
                LF_texture(r, c) = (1.0f - alpha_S) * L_0(r, c) + alpha_S * L_1(r, c) + beta_L * LF_complement(r, c);
            }
        }
    };
    if (task_thread_pool) task_thread_pool->AddTaskRangeAndWait(resolution_LF, LF_synthesis);
    else LF_synthesis(0, resolution_LF);

    // Offset applied during LF resize, it can be used to apply the skin tone
    Vector3 offset = Vector3::Zero();
    if (params.texture_type == TextureType::ALBEDO)
    {
        offset = m_slModel.skin_tone(v);
    }

    // LF resize
    texture = detail::ResizeImage(LF_texture, resolution_HF, offset, task_thread_pool);
    
    // HF neutral
    HF_neutral = detail::ModelDataToImageType(neutralModelData);

    // Complete NEUTRAL: Add LF and HF
    auto neutral_synthesis = [&](int start, int end) {
        const int size = 3 * (int)texture.cols();
        Eigen::Map<Eigen::VectorXf> texture_flattened((float*)texture.data(), texture.size() * 3);
        Eigen::Map<const Eigen::VectorXf> HF_neutral_flattened((const float*)HF_neutral.data(), HF_neutral.size() * 3);
        texture_flattened.segment(start * size, (end - start) * size) += beta_H * HF_neutral_flattened.segment(start * size, (end - start) * size);
    };
    if (task_thread_pool) task_thread_pool->AddTaskRangeAndWait(resolution_HF, neutral_synthesis, 8); // TODO: use better hint based on number of cores?
    else neutral_synthesis(0, resolution_HF);

    // If an animated map is requested, add delta
    if (params.map_id > 0)
    {
        // LF animated delta
        LF_delta = detail::ModelDataToImageType(modelDataLF);
        LF_delta = detail::ResizeImage(LF_delta, resolution_HF, Vector3::Zero(), task_thread_pool);

        // HF animated delta
        HF_delta = detail::ModelDataToImageType(modelData);

        // Complete ANIMATED: Add deltas
        auto animated_synthesis = [&](int start, int end) {
            for (int r = start; r < end; ++r) {
                for (int c = 0; c < resolution_HF; ++c) {
                    texture(r, c) += beta_L * LF_delta(r, c) + beta_H * HF_delta(r, c);
                }
            }
        };
        if (task_thread_pool) task_thread_pool->AddTaskRangeAndWait(resolution_HF, animated_synthesis);
        else animated_synthesis(0, resolution_HF);
    }

    // Clip, set range, and copy to output
    Eigen::Map<Eigen::Matrix<Eigen::Vector4<uint8_t>, -1, -1, Eigen::RowMajor>> texture_BGRA(out_data, params.resolution, params.resolution);
    auto finalize_synthesis = [&](int start, int end) {
#ifdef TS_SSE_SUPPORT_TS_MODEL
        if ((texture.cols() % 4) == 0)
        {
            std::uint8_t* outPtr = (std::uint8_t*)(texture_BGRA.data() + start * texture_BGRA.cols());
            const __m128* inPtr = (const __m128*)(texture.data() + start * texture.cols());
            int outArray[12];
            int pixelsToProcess = (int)texture_BGRA.cols() * (end - start);
            for (int i = 0; i < pixelsToProcess / 4; ++i)
            {
                for (int k = 0; k < 3; ++k)
                {
                    __m128 result = _mm_min_ps(inPtr[3 * i + k], _mm_set1_ps(1.0f));
                    result = _mm_max_ps(result, _mm_setzero_ps());
                    result = _mm_mul_ps(result, _mm_set1_ps(255.0f));
                    __m128i out = _mm_cvttps_epi32(result);
                    _mm_store_si128((__m128i *)(outArray + k * 4), out);
                }
                for (int j = 0; j < 4; ++j)
                {
                    outPtr[4 * (4 * i + j) + 2] = (std::uint8_t)outArray[3 * j + 0];
                    outPtr[4 * (4 * i + j) + 1] = (std::uint8_t)outArray[3 * j + 1];
                    outPtr[4 * (4 * i + j) + 0] = (std::uint8_t)outArray[3 * j + 2];
                    outPtr[4 * (4 * i + j) + 3] = 255;
                }
            }
        }
        else
#endif // TS_SSE_SUPPORT_TS_MODEL
        {
            for (int r = start; r < end; ++r) {
                for (int c = 0; c < params.resolution; ++c) {
                    Eigen::Vector3f value = (texture(r, c).array()).min(1.0f).max(0.0f) * 255.0f;
                    texture_BGRA(r, c)[0] = static_cast<uint8_t>(value[2]);
                    texture_BGRA(r, c)[1] = static_cast<uint8_t>(value[1]);
                    texture_BGRA(r, c)[2] = static_cast<uint8_t>(value[0]);
                    texture_BGRA(r, c)[3] = static_cast<uint8_t>(255);
                }
            }
        }
    };
    if (task_thread_pool) task_thread_pool->AddTaskRangeAndWait(params.resolution, finalize_synthesis);
    else finalize_synthesis(0, params.resolution);
    
    return true;
}

bool TextureModel::GetTexture(Eigen::Vector4<uint8_t>* const out_data,
                              const SynthesizeParams& params,
                              IModel_Data_Provider& modelDataProvider,
                              TITAN_NAMESPACE::TaskThreadPool* task_thread_pool) const
{
    if (params.HF_index < 0 || params.HF_index >= m_params.n_HF_index)
        return false;
    if (params.map_id < 0 || params.map_id >= m_params.n_textures_of_type_per_chr.at(params.texture_type))
        return false;
    
    if (params.texture_type == TextureType::ALBEDO)
        return Synthesize(out_data, params, modelDataProvider, task_thread_pool);
    else
        return DirectSelection(out_data, params, modelDataProvider, task_thread_pool);
}

TextureModel::Vector2 TextureModel::VuiToV(const Vector2& v_ui) const
{
    CARBON_ASSERT(v_ui[0] >= 0.0f && v_ui[0] <= 1.0f, "v_ui values out of bounds");
    CARBON_ASSERT(v_ui[1] >= 0.0f && v_ui[1] <= 1.0f, "vui values out of bounds");

    const Vector2 v_ui_transformed = ApplyAxisTransform(v_ui, m_params.v_ui_axis_transform);

    const auto coeffs = m_slModel.coeff_all();
    const float v0_min = coeffs.row(0).minCoeff();
    const float v0_max = coeffs.row(0).maxCoeff();

    // Apply full range to v0
    const float v0 = v0_min + v_ui_transformed[0] * (v0_max - v0_min);

    // Apply map range to v1: 1) Find closest v0 in the map and corresponding limits for v1
    const auto map_length = m_vToVuiMap.rows();
    const int v0_i = int((map_length - 1.0) * v_ui_transformed[0]);
    const float v1_min = m_vToVuiMap(v0_i, 0);
    const float v1_max = m_vToVuiMap(v0_i, 1);

    // 2) Apply range to v1
    const float v1 = v1_min + v_ui_transformed[1] * (v1_max - v1_min);

    return Vector2(v0, v1);
}

TextureModel::Vector2 TextureModel::VToVui(const Vector2& v) const
{
    // calculate v_ui_0
    const auto coeffs = m_slModel.coeff_all();
    const float v0_min = coeffs.row(0).minCoeff();
    const float v0_max = coeffs.row(0).maxCoeff();
    const float v_ui_0 = (v(0) - v0_min) / (v0_max - v0_min);

    // calculate v_ui_1
    const int n_points = static_cast<int>(m_vToVuiMap.rows());
    const int closest_v0_i = static_cast<int>((n_points - 1) * v_ui_0);
    const float v1_min = m_vToVuiMap(closest_v0_i, 0);
    const float v1_max = m_vToVuiMap(closest_v0_i, 1);
    const float v_ui_1 = (v(1) - v1_min) / (v1_max - v1_min);

    // apply axis transform
    const Vector2 v_ui = ApplyAxisTransform(Vector2(v_ui_0, v_ui_1), m_params.v_ui_axis_transform);
    return v_ui;
}

TextureModel::Vector2 TextureModel::ApplyAxisTransform(const Vector2& v_ui, int vUiAxisTransform) const
{
    CARBON_ASSERT(v_ui[0] >= 0.0f && v_ui[0] <= 1.0f, "v_ui values out of bounds");
    CARBON_ASSERT(v_ui[1] >= 0.0f && v_ui[1] <= 1.0f, "v_ui values out of bounds");

    Vector2 vuitransformed = v_ui;
    switch (vUiAxisTransform) {
        case 0: // No transform
            break;
        case 1: // Flip horizontally
            vuitransformed[0] = 1.0f - vuitransformed[0];
            break;
        case 2: // Flip vertically
            vuitransformed[1] = 1.0f - vuitransformed[1];
            break;
        case 3: // Flip horizontally and vertically
            vuitransformed[0] = 1.0f - vuitransformed[0];
            vuitransformed[1] = 1.0f - vuitransformed[1];
            break;
        default:
            CARBON_CRITICAL("Invalid axis transform");
    }

    return vuitransformed;
}

TextureModel::Vector2 TextureModel::ProjectSkinTone(const Vector3& skin_tone) const
{
    return m_slModel.ProjectSkinTone(skin_tone);
}

TextureModel::Vector3 TextureModel::BodyAlbedoGain(const Vector2& vui) const
{
    const float x = vui(0);
    const float curve = 2 * x * x - 5 * x + 4;
    return Vector3(3.0f, 2.0f, 5.0f) * curve;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)