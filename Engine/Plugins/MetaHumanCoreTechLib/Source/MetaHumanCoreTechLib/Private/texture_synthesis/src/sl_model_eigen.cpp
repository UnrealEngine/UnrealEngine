// Copyright Epic Games, Inc. All Rights Reserved.

#include <ts/sl_model_eigen.h>
#include <ts/ResizeHelper.h>
#include <ts/texture_eigen.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

SLModelEigen::SLModelEigen(Eigen::VectorX<Scalar>&& sl_model_skin_tones_pca_mu,
                           MatrixType&& sl_model_skin_tones_pca_S,
                           MatrixType&& sl_model_skin_tones_pca_T,
                           MatrixType&& sl_model_skin_tones_pca_V,
                           std::vector<MatrixType>&& sl_model_B_albedos_normalized_LF_downsized_models,
                           std::vector<MatrixType>&& sl_model_B_normals_LF_downsized_models,
                           int rows,
                           int cols)
    : m_skinTonesPca(std::move(sl_model_skin_tones_pca_mu), std::move(sl_model_skin_tones_pca_S), std::move(sl_model_skin_tones_pca_T), std::move(sl_model_skin_tones_pca_V))\
    , m_albedosNormalizedLFModels(std::move(sl_model_B_albedos_normalized_LF_downsized_models))
    , m_normalsLFModels(std::move(sl_model_B_normals_LF_downsized_models))
    , m_rows(rows)
    , m_cols(cols)
{}

bool SLModelEigen::IsValid() const
{
    if (m_skinTonesPca.Size() != 3)
    {
        LOG_ERROR("unexpected skin tones pca size: {} instead of 3", m_skinTonesPca.Size());
        return false;
    }
    if (m_skinTonesPca.NumCoeffs() != 2) 
    {
        LOG_ERROR("unexpected skin tones pca coefficients size: {} instead of 2", m_skinTonesPca.NumCoeffs());
        return false;
    }
    const int size = m_rows * m_cols * 3;
    for (const auto& matrix : m_albedosNormalizedLFModels)
    {
        if (matrix.cols() != size)
        {
            LOG_ERROR("unexpected LF albedo size: {} instead of {}", matrix.cols(), size);
            return false;
        }
    }
    for (const auto& matrix : m_normalsLFModels)
    {
        if (matrix.cols() != size)
        {
            LOG_ERROR("unexpected LF normals size: {} instead of {}", matrix.cols(), size);
            return false;
        }
    }
    return true;
}

SLModelEigen::ImageType SLModelEigen::SynthesizeAlbedoLF(
    const Vector2& v,
    int mapId,
    int outputRows,
    int outputCols,
    TITAN_NAMESPACE::TaskThreadPool* taskThreadPool) const
{
    // linear regression
    const MatrixType& LFModel = AlbedosModel(mapId);
    const VectorX albedo_normalized_LF_downsized_c1 = LinearRegression(v, LFModel);

#ifdef TS_OLD_DATA_FORMAT
    const auto albedo_normalized_LF_downsized_rgb = ts::TextureEigen::reshape_square_cwh2hwc(albedo_normalized_LF_downsized_c1, m_rows, m_cols);
#else
    const auto albedo_normalized_LF_downsized_rgb = ts::TextureEigen::reshape_square_hwc2hwc(albedo_normalized_LF_downsized_c1, m_rows, m_cols);
#endif
    
    // resize to full resolution and add skin tone
    const Vector3 tone = SkinTone(v);
    ImageType out = ResizeImageCubic3f(albedo_normalized_LF_downsized_rgb, outputRows, outputCols, tone, taskThreadPool);
    
    return out;
}

SLModelEigen::ImageType SLModelEigen::SynthesizeNormalLF(
    const Vector2& v,
    int mapId,
    int outputRows,
    int outputCols,
    TITAN_NAMESPACE::TaskThreadPool* taskThreadPool) const
{
    // linear regression
    const MatrixType& LFModel = NormalsModel(mapId);
    const VectorX normal_LF_downsized_c1 = LinearRegression(v, LFModel);

#ifdef TS_OLD_DATA_FORMAT
    const auto normal_LF_downsized_rgb = ts::TextureEigen::reshape_square_cwh2hwc(normal_LF_downsized_c1, m_rows, m_cols);
#else
    const auto normal_LF_downsized_rgb = ts::TextureEigen::reshape_square_hwc2hwc(normal_LF_downsized_c1, m_rows, m_cols);
#endif

    // resize to full resolution
    ImageType out = ResizeImageCubic3f(normal_LF_downsized_rgb, outputRows, outputCols, Vector3::Zero(), taskThreadPool);

    return out;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
