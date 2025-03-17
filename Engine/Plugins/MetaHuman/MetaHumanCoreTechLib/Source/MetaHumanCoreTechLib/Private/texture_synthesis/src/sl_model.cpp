// Copyright Epic Games, Inc. All Rights Reserved.

#include <ts/sl_model.h>
#include <ts/utils/ts_utils.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

SLModel::VectorX SLModel::linear_regression(const SLModel::Vector2& v, const SLModel::MatrixType& B)
{
    return B.transpose() * Vector3(Scalar(1), v[0], v[1]);
}

SLModel::SLModel(const TextureModelParams& params)
    : m_res_LF(params.resolution_LF)
{}

bool SLModel::Load(IModel_Data_Provider& modelDataProvider)
{
    // Load skin tones PCA
    Eigen::VectorX<Scalar> mu = detail::ModelDataToEigenMap<float>(modelDataProvider.load(Data_Type::pca_mu));
    MatrixType S = detail::ModelDataToEigenMap<float>(modelDataProvider.load(Data_Type::pca_S));
    MatrixType T = detail::ModelDataToEigenMap<float>(modelDataProvider.load(Data_Type::pca_T));
    MatrixType V = detail::ModelDataToEigenMap<float>(modelDataProvider.load(Data_Type::pca_V));
    m_skin_tones_pca = PCA<MatrixType>(std::move(mu),
                                       std::move(S),
                                       std::move(T),
                                       std::move(V));

    // Load LF model
    m_LF_model = detail::ModelDataToEigenMap<float>(modelDataProvider.load(TextureType::ALBEDO));

    return is_valid();
}

bool SLModel::is_valid() const
{
    if (m_skin_tones_pca.Size() != 3)
    {
        LOG_ERROR("unexpected skin tones pca size: {} instead of 3", m_skin_tones_pca.Size());
        return false;
    }
    if (m_skin_tones_pca.NumCoeffs() != 2) 
    {
        LOG_ERROR("unexpected skin tones pca coefficients size: {} instead of 2", m_skin_tones_pca.NumCoeffs());
        return false;
    }
    const int size = m_res_LF * m_res_LF * 3;
    if (m_LF_model.cols() != size)
    {
        LOG_ERROR("unexpected LF model size: {} instead of {}", m_LF_model.cols(), size);
        return false;
    }
    return true;
}

const SLModel::MatrixType& SLModel::LF_model() const
{
    return m_LF_model;
}

SLModel::ImageType SLModel::synthesize_neutral_LF(const Vector2& v) const
{
    const VectorX texture_LF_c1 = linear_regression(v, m_LF_model);
    const auto texture_LF = detail::reshape_square_hwc2hwc(texture_LF_c1);
    
    return texture_LF;
}

SLModel::Vector2 SLModel::ProjectSkinTone(const Vector3& skin_tone) const
{
    const auto T = m_skin_tones_pca.T();
    const auto T_pseudoinv = (T.transpose() * T).inverse() * T.transpose();
    return T_pseudoinv * (skin_tone - m_skin_tones_pca.Mu());
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
