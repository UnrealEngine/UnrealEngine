// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <nrr/JointPatchBlendModel.h>

#include <carbon/common/Log.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

template <class T>
void JointPatchBlendModel<T>::SetJointChannel(int numJoints,
                                              std::vector<std::string> jointNames,
                                              int jointRegionIndex,
                                              Eigen::SparseMatrix<T> skinWeights)
{
    m_numJoints = numJoints;
    m_jointNames = std::move(jointNames);
    m_jointRegionIndex = jointRegionIndex;
    m_skinWeights = std::move(skinWeights);
}

template <class T>
void JointPatchBlendModel<T>::SetJointChannelFrom(const IdentityBlendModel<T>& identityModel)
{
    SetJointChannel(identityModel.NumJoints(),
                    identityModel.JointNames(),
                    identityModel.JointRegionIndex(),
                    identityModel.SkinWeights());
}

template <class T>
void JointPatchBlendModel<T>::LoadModelBinary(const std::string& filename)
{
    auto model = std::make_shared<PatchBlendModel<T>>();
    model->LoadModelBinary(filename);
    m_model = std::move(model);

    // Read the file a second time as an identity model purely for the joint channel. The cost is
    // paid once at load, and only body/unified models carry anything to find.
    IdentityBlendModel<T> identityModel;
    identityModel.LoadModelBinary(filename);
    SetJointChannelFrom(identityModel);
}

template <class T>
void JointPatchBlendModel<T>::ApplyJointSkinning(Eigen::Matrix<T, 3, -1>& output) const
{
    if (!m_model || !HasJointChannel())
    {
        return;
    }

    const int nj = m_numJoints;
    const int nMesh = m_model->NumVertices() - nj;

    // The caller's matrix must be the model's own stacked point cloud; anything else cannot be sliced
    // into [joints | mesh] by these counts.
    if (static_cast<int>(output.cols()) != m_model->NumVertices())
    {
        LOG_WARNING("joint skinning skipped: output has {} columns but the model has {} stacked points",
                    static_cast<int>(output.cols()), m_model->NumVertices());
        return;
    }

    // The skin operator has to map [nMesh x nj]. A mismatch means the model and its joint channel
    // disagree, which silently evaluating as if there were no joints would hide, so say so.
    if (static_cast<int>(m_skinWeights.rows()) != nMesh || static_cast<int>(m_skinWeights.cols()) != nj || nMesh <= 0)
    {
        LOG_WARNING("joint skinning skipped: skin operator is {}x{} but the model has {} mesh vertices "
                    "and {} joints; the mesh will not follow its joints",
                    static_cast<int>(m_skinWeights.rows()), static_cast<int>(m_skinWeights.cols()), nMesh, nj);
        return;
    }

    // Joint deltas relative to the mean (base) joint positions, which live in the leading nj columns.
    const Eigen::Matrix<T, 3, -1> jointDeltas = output.leftCols(nj) - m_model->BaseVertices().leftCols(nj);
    // meshPull(:,v) = Σ_j W(v,j) · jointDeltas(:,j) == (W · jointDeltas^T)^T  (sparse x dense)
    const Eigen::Matrix<T, 3, -1> meshPull = (m_skinWeights * jointDeltas.transpose()).transpose();
    output.rightCols(nMesh) += meshPull;
}

template <class T>
Eigen::Matrix<T, 3, -1> JointPatchBlendModel<T>::DeformedVertices(const typename PatchBlendModel<T>::State& state,
                                                                  const Eigen::VectorX<T>& vertexDeltaScales) const
{
    if (!m_model)
    {
        CARBON_CRITICAL("JointPatchBlendModel has no wrapped PatchBlendModel");
    }
    Eigen::Matrix<T, 3, -1> output = m_model->DeformedVertices(state, vertexDeltaScales);
    ApplyJointSkinning(output);
    return output;
}

template <class T>
Eigen::Matrix<T, 3, -1> JointPatchBlendModel<T>::DeformedVertices(typename PatchBlendModel<T>::OptimizationState& state,
                                                                  bool updateModes) const
{
    if (!m_model)
    {
        CARBON_CRITICAL("JointPatchBlendModel has no wrapped PatchBlendModel");
    }
    Eigen::Matrix<T, 3, -1> output = m_model->DeformedVertices(state, updateModes);
    ApplyJointSkinning(output);
    return output;
}

template class JointPatchBlendModel<float>;
template class JointPatchBlendModel<double>;

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
