// Copyright Epic Games, Inc. All Rights Reserved.

#include <nrr/DmtModel.h>
#include <carbon/utils/Timer.h>
#include <nls/geometry/Procrustes.h>
#include <nls/math/ParallelBLAS.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

template <class T>
DmtModel<T>::DmtModel(
    std::shared_ptr<const PatchBlendModel<T>> patchBlendModel,
    const std::vector<int>& vertexIndices,
    int vertexIndexOffset,
    bool singleRegionPerLandmark,
    T regularizationWeight,
    const std::shared_ptr<TaskThreadPool>& taskThreadPool)
    : m_patchBlendModel(patchBlendModel)
    , m_modelData()
    , m_taskThreadPool(taskThreadPool)
{
    Init(vertexIndices, vertexIndexOffset, singleRegionPerLandmark, regularizationWeight);
}

template <class T>
void DmtModel<T>::Init(const std::vector<int>& vertexIndices, int vertexIndexOffset, bool singleRegionPerLandmark, T regularizationWeight)
{
    auto modelData = std::make_shared<Data>();
    const int numRegions = m_patchBlendModel->NumPatches();

    // prepare forward dmt
    modelData->numParameters = 0;
    for (int regionIndex = 0; regionIndex < numRegions; ++regionIndex)
    {
        modelData->numParameters += m_patchBlendModel->NumPcaModesForPatch(regionIndex);
    }
    Eigen::Matrix<T, 3, -1> baseVertices = m_patchBlendModel->BaseVertices();
    modelData->base.resize(3, (int)vertexIndices.size());

    modelData->regionVertexIds.clear();
    modelData->regionVertexIds.resize(numRegions);
    std::vector<std::vector<int>> modeSamples(numRegions);

    for (int idx = 0; idx < (int)vertexIndices.size(); ++idx)
    {
        const int vID = vertexIndices[idx] + vertexIndexOffset;
        modelData->base.col(idx) = baseVertices.col(vID);
        if (singleRegionPerLandmark)
        {
            int bestK = 0;
            for (int k = 0; k < (int)m_patchBlendModel->BlendMatrix()[vID].size(); ++k)
            {
                if (std::get<2>(m_patchBlendModel->BlendMatrix()[vID][k]) > std::get<2>(m_patchBlendModel->BlendMatrix()[vID][bestK]))
                {
                    bestK = k;
                }
            }
            // only use landmark with highest weight
            {
                const auto& [regionIndex, region_vID, _]  = m_patchBlendModel->BlendMatrix()[vID][bestK];
                modelData->regionVertexIds[regionIndex].push_back(idx);
                modeSamples[regionIndex].push_back(3 * region_vID + 0);
                modeSamples[regionIndex].push_back(3 * region_vID + 1);
                modeSamples[regionIndex].push_back(3 * region_vID + 2);
            }

            // also add regions that have exactly the same weight
            for (int k = 0; k < (int)m_patchBlendModel->BlendMatrix()[vID].size(); ++k)
            {
                if (k != bestK && std::get<2>(m_patchBlendModel->BlendMatrix()[vID][k]) == std::get<2>(m_patchBlendModel->BlendMatrix()[vID][bestK]))
                {
                    const auto& [regionIndex, region_vID, _]  = m_patchBlendModel->BlendMatrix()[vID][k];
                    modelData->regionVertexIds[regionIndex].push_back(idx);
                    modeSamples[regionIndex].push_back(3 * region_vID + 0);
                    modeSamples[regionIndex].push_back(3 * region_vID + 1);
                    modeSamples[regionIndex].push_back(3 * region_vID + 2);
                }
            }
        }
        else
        {
            for (const auto& [regionIndex, region_vID, _] : m_patchBlendModel->BlendMatrix()[vID])
            {
                modelData->regionVertexIds[regionIndex].push_back(idx);
                modeSamples[regionIndex].push_back(3 * region_vID + 0);
                modeSamples[regionIndex].push_back(3 * region_vID + 1);
                modeSamples[regionIndex].push_back(3 * region_vID + 2);
            }
        }
    }

    modelData->modelMatrices.clear();
    modelData->modelMatrices.resize(numRegions);

    for (int regionIndex = 0; regionIndex < numRegions; ++regionIndex)
    {
        const Eigen::MatrixX<T> A = m_patchBlendModel->PatchModels()[regionIndex].Modes(rt::LinearVertexModel<T>::EvaluationMode::STATIC)(modeSamples[regionIndex], Eigen::all);
        const Eigen::Matrix<T, -1, -1> E = Eigen::Matrix<T, -1, -1>::Identity(A.cols(), A.cols());
        modelData->modelMatrices[regionIndex] = (A.transpose() * A + regularizationWeight * E).inverse() * A.transpose();
    }

    // prepare inverse dmt
    modelData->inverseModelMatrices.clear();
    modelData->inverseModelMatrices.resize(numRegions);

    auto calculateModesDmtMatrices = [&](int start, int end) {
        for (int regionIndex = start; regionIndex < end; ++regionIndex)
        {
            // modes dmt matrix: size (full region vertices x dmt region markers)
            // R_i * Modes_i * DMTMatrix_i
            // rotation is applied when filling matrix A
            modelData->inverseModelMatrices[regionIndex].noalias() = m_patchBlendModel->PatchModels()[regionIndex].Modes(rt::LinearVertexModel<T>::EvaluationMode::STATIC) * modelData->modelMatrices[regionIndex];
        }
    };
    if (m_taskThreadPool) m_taskThreadPool->AddTaskRangeAndWait(m_patchBlendModel->NumPatches(), calculateModesDmtMatrices);
    else calculateModesDmtMatrices(0, m_patchBlendModel->NumPatches());

    m_modelData = modelData;

    // calculate inverse dmt in canonical space ()
    modelData->canonicalInverseDmtMatrix = CreateCanonicalInverseDmtMatrix();
}

template <class T>
Eigen::VectorX<T> DmtModel<T>::ForwardDmt(const Eigen::Matrix<T, 3, -1>& targetData) const
{
    CARBON_ASSERT(m_modelData->base.cols() == targetData.cols(), "Input weights should be of same dimensionality as target vertices.");

    const Eigen::Matrix<T, 3, -1> centeredTarget = targetData - m_modelData->base;
    Eigen::VectorX<T> parameters = Eigen::VectorX<T>::Zero(m_modelData->numParameters);
    int rangeStart = 0;
    for (int regionIndex = 0; regionIndex < (int)m_modelData->modelMatrices.size(); ++regionIndex)
    {
        const int rangeLength = (int)m_modelData->modelMatrices[regionIndex].rows();
        const Eigen::Matrix<T, 3, -1> b = centeredTarget(Eigen::all, m_modelData->regionVertexIds[regionIndex]);
        parameters.segment(rangeStart, rangeLength) = m_modelData->modelMatrices[regionIndex] * b.reshaped();
        rangeStart += rangeLength;
    }

    return parameters;
}

template <class T>
Eigen::Matrix<T, -1, -1, Eigen::RowMajor> DmtModel<T>::CreateInverseDmtMatrix(const typename PatchBlendModel<T>::State& modelState, bool inCanconicalSpace) const
{
    // Inverse DMT to get closest to patch model state
    // Minimize: || sum ( wi (R_i * (Mean_i + Modes_i * DMTMatrix_i * markers) + ti) ) - target ||
    // Minimize: || sum ( wi (R_i * Mean_i + ti)) + sum ( wi (R_i * Modes_i * DMTMatrix_i * markers) ) - target ||

    Eigen::Matrix<T, -1, -1, Eigen::RowMajor> A = Eigen::Matrix<T, -1, -1, Eigen::RowMajor>::Zero(m_patchBlendModel->NumVertices() * 3, m_modelData->base.size());

    // get scale / rotation matrices
    std::vector<Eigen::Matrix<T, 3, 3>> sR(m_patchBlendModel->NumPatches(), Eigen::Matrix<T, 3, 3>::Identity());
    if (!inCanconicalSpace)
    {
        for (int regionIndex = 0; regionIndex < m_patchBlendModel->NumPatches(); ++regionIndex)
        {
            sR[regionIndex] = modelState.PatchRotation(regionIndex).toRotationMatrix() * modelState.PatchScale(regionIndex);
        }
    }

    // fill matrix A
    auto fillAtA = [&](int start, int end) {
        for (int vID = start; vID < end; ++vID)
        {
            for (const auto& [regionIndex, regionVertexIndex, weight] : m_patchBlendModel->BlendMatrix()[vID])
            {
                for (int j = 0; j < (int)m_modelData->regionVertexIds[regionIndex].size(); ++j)
                {
                    const int markerId = m_modelData->regionVertexIds[regionIndex][j];
                    A.block(3 * vID, 3 * markerId, 3, 3).noalias() += weight * sR[regionIndex] * m_modelData->inverseModelMatrices[regionIndex].block(3 * regionVertexIndex, 3 * j, 3, 3);
                }
            }
        }
    };
    if (m_taskThreadPool) m_taskThreadPool->AddTaskRangeAndWait(m_patchBlendModel->NumVertices(), fillAtA);
    else fillAtA(0, m_patchBlendModel->NumVertices());

    return A;
}

template <class T>
Eigen::Matrix<T, -1, -1, Eigen::RowMajor> DmtModel<T>::CreateCanonicalInverseDmtMatrix() const
{
    Eigen::Matrix<T, -1, -1, Eigen::RowMajor> A = CreateInverseDmtMatrix(m_patchBlendModel->CreateState(), /*inCanonicalSpace=*/true);
    Eigen::MatrixX<T> AtA(A.cols(), A.cols());
    ParallelAtALower<T>(AtA, A, m_taskThreadPool.get());
    Eigen::MatrixX<T> AtA2 = AtA.template selfadjointView<Eigen::Lower>();
    Eigen::Matrix<T, -1, -1, Eigen::RowMajor> AtAinv = AtA2.inverse();
    Eigen::Matrix<T, -1, -1, Eigen::RowMajor> canonicalInverseDmtMatrix;
    // canonicalInverseDmtMatrix = AtAinv * A.transpose();
    canonicalInverseDmtMatrix.resize(AtAinv.rows(), A.rows());
    auto matMul = [&](int start, int end) {
        canonicalInverseDmtMatrix(Eigen::seqN(start, end - start), Eigen::all).noalias() = AtAinv(Eigen::seqN(start, end - start), Eigen::all) * A.transpose();
    };
    if (m_taskThreadPool) m_taskThreadPool->AddTaskRangeAndWait((int)AtAinv.rows(), matMul);
    else matMul(0, (int)AtAinv.rows());

    return canonicalInverseDmtMatrix;
}

template <class T>
Eigen::Matrix<T, 3, -1> DmtModel<T>::InverseDmt(const typename PatchBlendModel<T>::State& modelState, bool inCanconicalSpace) const
{
    CARBON_ASSERT(m_modelData && m_patchBlendModel, "InverseDmtModel has not been initialized");
    CARBON_ASSERT(modelState.NumPatches() == (int)m_modelData->modelMatrices.size(), "num patches are not matching");
    CARBON_ASSERT((int)modelState.ConcatenatePatchPcaWeights().size() == m_modelData->numParameters, "num parameters are not matching");

    Eigen::Matrix<T, 3, -1> mean;
    Eigen::Matrix<T, 3, -1> target;

    if (inCanconicalSpace)
    {
        // estimate dmt markers in canonical space
        typename PatchBlendModel<T>::State canoncialState = m_patchBlendModel->CreateState();
        canoncialState.SetConcatenatedPatchPcaWeights(modelState.ConcatenatePatchPcaWeights());
        target = m_patchBlendModel->DeformedVertices(canoncialState);
        mean = m_patchBlendModel->BaseVertices();
        Eigen::VectorX<T> markers = m_modelData->canonicalInverseDmtMatrix * (target - mean).reshaped();
        return markers.reshaped(3, markers.size() / 3) + m_modelData->base;
    }
    else
    {
        // estimate dmt markers taking per region transformation into account
        typename PatchBlendModel<T>::State rigidOnlyState = modelState;
        rigidOnlyState.SetConcatenatedPatchPcaWeights(Eigen::VectorX<T>::Zero(rigidOnlyState.ConcatenatePatchPcaWeights().size()));
        target = m_patchBlendModel->DeformedVertices(modelState);
        mean = m_patchBlendModel->DeformedVertices(rigidOnlyState);
    }

    // Inverse DMT to get closest to patch model state
    // Minimize: || sum ( wi (R_i * (Mean_i + Modes_i * DMTMatrix_i * markers) + ti) ) - target ||
    // Minimize: || sum ( wi (R_i * Mean_i + ti)) + sum ( wi (R_i * Modes_i * DMTMatrix_i * markers) ) - target ||

    // A size: (full target vertices x all dmt markers)
    Eigen::Matrix<T, -1, -1, Eigen::RowMajor> A = CreateInverseDmtMatrix(modelState, inCanconicalSpace);
    Eigen::VectorX<T> b = (target - mean).reshaped();

    // calculate AtA
    Eigen::MatrixX<T> AtA(A.cols(), A.cols());
    ParallelAtALower<T>(AtA, A, m_taskThreadPool.get());

    // solve for marker positions
    Eigen::VectorX<T> markers = AtA.template selfadjointView<Eigen::Lower>().llt().solve(A.transpose() * b);

    return markers.reshaped(3, markers.size() / 3) + m_modelData->base;
}

// explicitly instantiate the DmtModel classes
template class DmtModel<float>;
template class DmtModel<double>;

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
