// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/utils/TaskThreadPool.h>
#include <carbon/Math.h>
#include <ts/pca_eigen.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

class SLModelEigen
{
public:
    using Scalar = float;
    using Vector2 = Eigen::Vector2<Scalar>;
    using Vector3 = Eigen::Vector3<Scalar>;
    using VectorX = Eigen::VectorX<Scalar>;
    using MatrixType = Eigen::Matrix<Scalar, -1, -1, Eigen::RowMajor>;
    using ImageType = Eigen::Matrix<Vector3, -1, -1, Eigen::RowMajor>;

public:
    SLModelEigen(VectorX&& sl_model_skin_tones_pca_mu,
                 MatrixType&& sl_model_skin_tones_pca_S,
                 MatrixType&& sl_model_skin_tones_pca_T,
                 MatrixType&& sl_model_skin_tones_pca_V,
                 std::vector<MatrixType>&& sl_model_B_albedos_normalized_LF_downsized_models,
                 std::vector<MatrixType>&& sl_model_B_normals_LF_downsized_models,
                 int rows,
                 int cols);
    SLModelEigen() {}

    //! @returns True if the low resolution model has valid data.
    bool IsValid() const;

    ImageType SynthesizeAlbedoLF(const Vector2& v, int map_id, int outputRows, int outputCols, TITAN_NAMESPACE::TaskThreadPool* taskThreadPool) const;
    ImageType SynthesizeNormalLF(const Vector2& v, int map_id, int outputRows, int outputCols, TITAN_NAMESPACE::TaskThreadPool* taskThreadPool) const;

    Vector3 SkinTone(const Vector2& v) const { return m_skinTonesPca.Reconstruct(v); }
    MatrixType CoeffAll() const { return m_skinTonesPca.CoeffAll(); }

    const MatrixType& AlbedosModel(int mapId) const { return m_albedosNormalizedLFModels[mapId]; }
    const MatrixType& NormalsModel(int mapId) const { return m_normalsLFModels[mapId]; }

    static VectorX LinearRegression(const Vector2& v, const MatrixType& B)
    {
        return B.transpose() * Vector3(Scalar(1), v[0], v[1]);
    }

private:
    PCAEigen<MatrixType> m_skinTonesPca;
    std::vector<MatrixType> m_albedosNormalizedLFModels;
    std::vector<MatrixType> m_normalsLFModels;
    int m_rows{};
    int m_cols{};
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
