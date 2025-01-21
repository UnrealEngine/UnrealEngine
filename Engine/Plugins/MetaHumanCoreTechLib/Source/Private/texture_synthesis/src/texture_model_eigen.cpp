// Copyright Epic Games, Inc. All Rights Reserved.

#include <ts/texture_model_eigen.h>
#include <ts/texture_eigen.h>

#if defined CARBON_ENABLE_SSE && CARBON_ENABLE_SSE
#ifdef TS_SSE_SUPPORT
#define TS_SSE_SUPPORT_TS_MODEL
#include <carbon/simd/SimdeWarnings.h>
CARBON_DISABLE_SIMDE_WARNINGS
#include <simde/x86/sse2.h>
CARBON_REENABLE_SIMDE_WARNINGS
#endif // TS_SSE_SUPPORT
#endif // defined CARBON_ENABLE_SSE && CARBON_ENABLE_SSE

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

namespace detail
{
    template <typename T>
    Eigen::Map<const Eigen::Matrix<T, -1, -1, Eigen::RowMajor>> MapDataToEigen(const ts::Model_Data& data_array)
    {
        const T* data = data_array.data<T>();
        size_t n_rows = data_array.rows();
        size_t n_cols = data_array.cols();
        return Eigen::Map<const Eigen::Matrix<T, -1, -1, Eigen::RowMajor>>(data, n_rows, n_cols);
    }
} // namespace detail

TextureModelParamsEigen::TextureModelParamsEigen(const TITAN_NAMESPACE::JsonElement& j)
{
    resolution = j["resolution"].Get<int>();
    resolution_LF = j["resolution_LF"].Get<int>();
    n_characters = j["n_characters"].Get<int>();
    lpf_sigma = j["lpf_sigma"].Get<float>();
    downsampling_method = j["downsampling_method"].Get<int>();
    upsampling_method = j["upsampling_method"].Get<int>();
    n_chr_albedos = j["n_chr_albedos"].Get<int>();
    n_chr_normals = j["n_chr_normals"].Get<int>();
    cs = j["cs"].Get<std::string>();
    sl_model_type = j["sl_model_type"].Get<std::string>();
    v_ui_axis_transform = j["v_ui_axis_transform"].Get<int>();
}

TextureModelEigen::TextureModelEigen(const TextureModelParamsEigen& params)
    : m_params(params)
	, m_slModel{}
	, m_modelDataProvider(nullptr)
	, m_vToVuiMap{}
	, m_uvMask3{}
{
}

bool TextureModelEigen::Load(IModel_Data_Provider* modelDataProvider)
{
    m_modelDataProvider = modelDataProvider;

    Eigen::VectorX<Scalar> mu = detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::pca_mu));
    MatrixType S = detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::pca_S));
    MatrixType T = detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::pca_T));
    MatrixType V = detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::pca_V));

    std::vector<MatrixType> sl_model_albedos_normalized_LF_downsized_models;
    std::vector<MatrixType> sl_model_normals_LF_downsized_models;
    
    sl_model_albedos_normalized_LF_downsized_models.emplace_back(detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::albedo, 0)));
    sl_model_albedos_normalized_LF_downsized_models.emplace_back(detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::albedo, 1)));
    sl_model_albedos_normalized_LF_downsized_models.emplace_back(detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::albedo, 2)));
    sl_model_albedos_normalized_LF_downsized_models.emplace_back(detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::albedo, 3)));
    sl_model_normals_LF_downsized_models.emplace_back(detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::normal, 0)));
    sl_model_normals_LF_downsized_models.emplace_back(detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::normal, 1)));
    sl_model_normals_LF_downsized_models.emplace_back(detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::normal, 2)));
    sl_model_normals_LF_downsized_models.emplace_back(detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::normal, 3)));

    ts::Model_Data uvMask = modelDataProvider->load(IModel_Data_Provider::Data_Type::uv_mask);
    const int rows = m_params.resolution;
    const int cols = m_params.resolution;
    if (uvMask.word_size() == 4 && uvMask.rows() == rows && uvMask.cols() == cols && uvMask.channels() == 3)
    {
        m_uvMask3 = detail::MapDataToEigen<Eigen::Vector3f>(uvMask);
    }
    else if (uvMask.word_size() == 1 && uvMask.rows() * uvMask.cols() * uvMask.channels() == rows * cols * 3)
    {
        // uv mask as uint8 npy
        m_uvMask3 = ImageType(rows, cols);
#ifdef TS_OLD_DATA_FORMAT
        for (int r = 0; r < rows; ++r)
        {
            for (int c = 0; c < cols; ++c)
            {
                for (int k = 0; k < 3; ++k)
                {
                    m_uvMask3(r, c)[k] = uvMask.data<uint8_t>()[k * rows * cols + c * rows + r] ? 1.0f : 0.0f;
                }
            }
        }
#else
        Eigen::Map<Eigen::VectorXf>((float*)m_uvMask3.data(), rows * cols * 3) = Eigen::Map<const Eigen::VectorX<uint8_t>>(uvMask.data<uint8_t>(), uvMask.rows() * uvMask.cols() * uvMask.channels()).template cast<float>();
#endif
    }
    else
    {
        CARBON_CRITICAL("invalid uv mask");
    }
    m_vToVuiMap = detail::MapDataToEigen<float>(modelDataProvider->load(IModel_Data_Provider::Data_Type::v_to_v_ui_map));
    
    m_slModel = SLModelEigen(std::move(mu), std::move(S), std::move(T), std::move(V), 
                             std::move(sl_model_albedos_normalized_LF_downsized_models),
                             std::move(sl_model_normals_LF_downsized_models),
                             m_params.resolution_LF,
                             m_params.resolution_LF);

    return IsValid();
}

bool TextureModelEigen::IsValid() const
{
    if (!m_slModel.IsValid()) 
    {
        LOG_ERROR("low res model is invalid");
        return false;
    }
    if ((int)m_uvMask3.rows() != m_params.resolution ||
        (int)m_uvMask3.cols() != m_params.resolution)
    {
        LOG_ERROR("invalid mask size: [{},{}] instead of [{},{}]", m_uvMask3.rows(), m_uvMask3.cols(), m_params.resolution, m_params.resolution);
        return false;
    }
    // TODO: add check for high resolution model, but it would require loading data?!
    return true;
}

bool TextureModelEigen::SynthesizeAlbedo(Eigen::Vector4<uint8_t>* outData,
                                         const Vector2& vui,
                                         const int HFchrIndex,
                                         const int mapId,
                                         TITAN_NAMESPACE::TaskThreadPool* taskThreadPool) const
{
    if (HFchrIndex < 0 || HFchrIndex >= m_params.n_characters) return false;
    if (mapId < 0 || mapId >= m_params.n_chr_albedos) return false;

    const int rows = m_params.resolution;
    const int cols = m_params.resolution;

    // Map v_ui to pca space
    const Eigen::MatrixXf v = VuiToV(vui);

    // Synthesize LF albedo
    ImageType albedo_LF_rgb = m_slModel.SynthesizeAlbedoLF(v, mapId, rows, cols, taskThreadPool);

    // Fetch and convert HF albedo
#ifdef TS_OLD_DATA_FORMAT
    ImageType albedo_HF_rgb = ts::TextureEigen::uint16_to_fp_reshape_square_cwh2hwc(detail::MapDataToEigen<std::uint16_t>(m_modelDataProvider->load(IModel_Data_Provider::Data_Type::albedo, mapId, HFchrIndex)).col(HFchrIndex));
#else
    ImageType albedo_HF_rgb = ts::TextureEigen::uint16_to_fp_reshape_square_hwc2hwc(detail::MapDataToEigen<std::uint16_t>(m_modelDataProvider->load(IModel_Data_Provider::Data_Type::albedo, mapId, HFchrIndex)).transpose());
#endif
    if (albedo_HF_rgb.rows() != rows || albedo_HF_rgb.cols() != cols)
    {
        LOG_ERROR("invalid HF albedo map size: [{},{}] instead of [{},{}}]", albedo_HF_rgb.rows(), albedo_HF_rgb.cols(), rows, cols);
        return false;
    }

    // add LF and HF, mask, clamp, convert to uint8_t, and reorder to bgra
    Eigen::Map<Eigen::Matrix<Eigen::Vector4<uint8_t>, -1, -1, Eigen::RowMajor>> albedo_sBGRA(outData, albedo_LF_rgb.rows(), albedo_LF_rgb.cols());

    auto processAlbedoRgb = [&](int start, int end) {
#ifdef TS_SSE_SUPPORT_TS_MODEL
        if ((albedo_LF_rgb.cols() % 4) == 0)
        {
            std::uint8_t* outPtr = (std::uint8_t*)(albedo_sBGRA.data() + start * albedo_LF_rgb.cols());
            const simde__m128* inPtrLF = (const simde__m128*)(albedo_LF_rgb.data() + start * albedo_LF_rgb.cols());
            const simde__m128* inPtrHF = (const simde__m128*)(albedo_HF_rgb.data() + start * albedo_LF_rgb.cols());
            const simde__m128* uvPtr = (const simde__m128*)(m_uvMask3.data() + start * albedo_LF_rgb.cols());
            int outArray[12];
            int pixelsToProcess = (int)albedo_sBGRA.cols() * (end - start);
            for (int i = 0; i < pixelsToProcess / 4; ++i)
            {
                for (int k = 0; k < 3; ++k)
                {
                    simde__m128 result = simde_mm_mul_ps(simde_mm_add_ps(inPtrLF[3 * i + k], inPtrHF[3 * i + k]), uvPtr[3 * i + k]);
                    result = simde_mm_min_ps(result, simde_mm_set1_ps(1.0f));
                    result = simde_mm_max_ps(result, simde_mm_setzero_ps());
                    result = simde_mm_mul_ps(result, simde_mm_set1_ps(255.0f));
                    simde__m128i out = simde_mm_cvttps_epi32(result);
                    simde_mm_store_si128((simde__m128i *)(outArray + k * 4), out);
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
            for (int r = start; r < end; ++r)
            {
                for (int c = 0; c < (int)albedo_LF_rgb.cols(); ++c)
                {
                    Eigen::Vector3f color = ((albedo_LF_rgb(r, c) + albedo_HF_rgb(r, c)).array() * m_uvMask3(r, c)[0]).min(1.0f).max(0) * 255.0f;
                    albedo_sBGRA(r, c)[0] = (uint8_t)color[2];
                    albedo_sBGRA(r, c)[1] = (uint8_t)color[1];
                    albedo_sBGRA(r, c)[2] = (uint8_t)color[0];
                    albedo_sBGRA(r, c)[3] = 255;
                }
            }
        }
    };

    if (taskThreadPool) taskThreadPool->AddTaskRangeAndWait((int)albedo_sBGRA.rows(), processAlbedoRgb);
    else processAlbedoRgb(0, (int)albedo_sBGRA.rows());

    return true;
}

bool TextureModelEigen::SynthesizeNormal(Eigen::Vector4<uint8_t>* outData,
                                         const Vector2& vui,
                                         const int HFchrIndex,
                                         const int mapId,
                                         TITAN_NAMESPACE::TaskThreadPool* taskThreadPool) const
{
    if (HFchrIndex < 0 || HFchrIndex >= m_params.n_characters) return false;
    if (mapId < 0 || mapId >= m_params.n_chr_normals) return false;

    const int rows = m_params.resolution;
    const int cols = m_params.resolution;

    // Map v_ui to pca space
    const Eigen::MatrixXf v = VuiToV(vui);

    // Synthesize LF normal
    ImageType normal_LF_rgb = m_slModel.SynthesizeNormalLF(v, mapId, rows, cols, taskThreadPool);

    // Retrieve HF normal
#ifdef TS_OLD_DATA_FORMAT
    ImageType normal_HF_rgb = ts::TextureEigen::uint16_to_fp_reshape_square_cwh2hwc(detail::MapDataToEigen<std::uint16_t>(m_modelDataProvider->load(IModel_Data_Provider::Data_Type::normal, mapId, HFchrIndex)).col(HFchrIndex));
#else
    ImageType normal_HF_rgb = ts::TextureEigen::uint16_to_fp_reshape_square_hwc2hwc(detail::MapDataToEigen<std::uint16_t>(m_modelDataProvider->load(IModel_Data_Provider::Data_Type::normal, mapId, HFchrIndex)).transpose());
#endif
    if (normal_HF_rgb.rows() != rows || normal_HF_rgb.cols() != cols)
    {
        LOG_ERROR("invalid HF normal map size: [{},{}] instead of [{},{}}]", normal_HF_rgb.rows(), normal_HF_rgb.cols(), rows, cols);
        return false;
    }

    // add LF and HF, normalize, mask, clamp, convert to uint8_t, and reorder to bgra
    Eigen::Map<Eigen::Matrix<Eigen::Vector4<uint8_t>, -1, -1, Eigen::RowMajor>> normal_sBGRA(outData, normal_LF_rgb.rows(), normal_LF_rgb.cols());

    auto processNormalRgb = [&](int start, int end) {
        Eigen::Vector3f offset(0.5f, 0.5f, 0.0f);
        Eigen::Vector3f scale(0.5f, 0.5f, 1.0f);
        for (int r = start; r < end; ++r)
        {
            for (int c = 0; c < (int)normal_sBGRA.cols(); ++c)
            {
                Eigen::Vector3f color = (((normal_LF_rgb(r, c) + normal_HF_rgb(r, c)).stableNormalized().array() * scale.array() + offset.array()) * m_uvMask3(r, c)[0]).min(1.0f).max(0) * 255.0f;
                normal_sBGRA(r, c)[0] = (uint8_t)color[2];
                normal_sBGRA(r, c)[1] = (uint8_t)color[1];
                normal_sBGRA(r, c)[2] = (uint8_t)color[0];
                normal_sBGRA(r, c)[3] = 255;
            }
        }

        // TODO: switch to SSE here
    };

    if (taskThreadPool) taskThreadPool->AddTaskRangeAndWait((int)normal_sBGRA.rows(), processNormalRgb);
    else processNormalRgb(0, (int)normal_sBGRA.rows());

    return true;
}

TextureModelEigen::Vector2 TextureModelEigen::VuiToV(const Vector2& vui) const
{
    CARBON_ASSERT(vui[0] >= 0.0f && vui[0] <= 1.0f, "vui values out of bounds");
    CARBON_ASSERT(vui[1] >= 0.0f && vui[1] <= 1.0f, "vui values out of bounds");

    const Vector2 vuiTransformed = ApplyAxisTransform(vui, m_params.v_ui_axis_transform);

    const float v0_min = m_vToVuiMap(0, 0);
    const float v0_max = m_vToVuiMap(m_vToVuiMap.rows() - 1, 0);

    Vector2 v;

    // Apply full range to v0
    const float v0 = v0_min + vuiTransformed[0] * (v0_max - v0_min);
    v[0] = v0;

    // Apply map range to v1: 1) Find closest v0 in the map and corresponding limits for v1
    const auto map_length = m_vToVuiMap.rows();
    const int closest_v0_i = int((map_length - 1) * vuiTransformed[0]);
    const float v1_min = m_vToVuiMap(closest_v0_i, 1);
    const float v1_max = m_vToVuiMap(closest_v0_i, 2);

    // 2) Apply range to v1
    const float v1 = v1_min + vuiTransformed[1] * (v1_max - v1_min);
    v[1] = v1;

    return v;
}

TextureModelEigen::Vector2 TextureModelEigen::ApplyAxisTransform(const Vector2& vui, int vUiAxisTransform) const
{
    CARBON_ASSERT(vui[0] >= 0.0f && vui[0] <= 1.0f, "vui values out of bounds");
    CARBON_ASSERT(vui[1] >= 0.0f && vui[1] <= 1.0f, "vui values out of bounds");

    Vector2 vuitransformed = vui;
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

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
