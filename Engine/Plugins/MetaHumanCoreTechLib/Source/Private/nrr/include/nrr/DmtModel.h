// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/utils/TaskThreadPool.h>
#include <nrr/PatchBlendModel.h>

#include <memory>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

template <class T>
class DmtModel
{
    struct Data
    {
        int numParameters;
        Eigen::Matrix<T, 3, -1> base;
        std::vector<Eigen::MatrixX<T>> modelMatrices;
        std::vector<std::vector<int>> regionVertexIds;

        // Inverse DMT to get closest to patch model state
        // Minimize: || sum ( wi (R_i * (Mean_i + Modes_i * DMTMatrix_i * markers) + ti) ) - target ||
        // individual matrices Modes_i * DMTMatrix_i
        std::vector<Eigen::Matrix<T, -1, -1>> inverseModelMatrices;
        // when optimizing in canonical space, optimization is || sum ( wi (Mean_i + Modes_i * DMTMatrix_i * markers) + ti) ) - target ||
        // and the full inverse matrix can be precomuted so that markers = canonicalInverseDmtMatrix * (target - base)
        Eigen::Matrix<T, -1, -1, Eigen::RowMajor> canonicalInverseDmtMatrix;
    };

public:
    DmtModel(std::shared_ptr<const PatchBlendModel<T>> patchBlendModel,
             const std::vector<int>& vertexIndices,
             int vertexIndexOffset,
             bool singleRegionPerLandmark,
             T regularizationWeight /*= T(0.03)*/,
             const std::shared_ptr<TaskThreadPool>& taskThreadPool);

    void Init(const std::vector<int>& vertexIndices, int vertexIndexOffset, bool singleRegionPerLandmark, T regularizationWeight);

    //! @solve for pca parameters based on landmarks. The landmarks should be in canconical space i.e. without any region transformation
    Eigen::VectorX<T> ForwardDmt(const Eigen::Matrix<T, 3, -1>& targetData) const;

    //! Inverse dmt i.e. evaluate canonical marker positions so that the dmt model best approximates the patch blend model state
    Eigen::Matrix<T, 3, -1> InverseDmt(const typename PatchBlendModel<T>::State& modelState, bool inCanconicalSpace) const;

private:
    //! Create matrix A for inverse dmt matrix i.e. || A * markers - target ||
    Eigen::Matrix<T, -1, -1, Eigen::RowMajor> CreateInverseDmtMatrix(const typename PatchBlendModel<T>::State& modelState, bool inCanconicalSpace) const;

    //! Create canonical inverse dmt matrix i.e. AtA.inv() * A.t() for || A * markers - target ||
    Eigen::Matrix<T, -1, -1, Eigen::RowMajor> CreateCanonicalInverseDmtMatrix() const;

private:
    //! patch blend model for the entire head (joints + assets)
    std::shared_ptr<const PatchBlendModel<T>> m_patchBlendModel;

    //! the linear dmt model
    std::shared_ptr<const Data> m_modelData;

    //! thread pool for parallelization
    std::shared_ptr<TaskThreadPool> m_taskThreadPool;
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
