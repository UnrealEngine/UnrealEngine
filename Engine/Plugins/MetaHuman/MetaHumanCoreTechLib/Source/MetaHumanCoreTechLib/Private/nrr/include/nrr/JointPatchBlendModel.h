// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Joint-aware wrapper around PatchBlendModel, for body/unified models only.
//
// The body model carries a dedicated joint region: the leading NumJoints() columns of the model's
// point cloud are joint positions rather than mesh vertices, and a skinning operator lets evaluated
// joint deltas pull the mesh that hangs off them. Face models have none of this.
//
// It lives here, wrapping PatchBlendModel by composition rather than extending it, for two reasons.
// PatchBlendModel has no virtual members (not even its destructor) and its State/OptimizationState
// befriend it by name, so a subclass could neither override evaluation nor reach the state it needs.
// And PatchBlendModel::DeformedVertices is the face-fitting hot path — MhFitCli and the toolbox run
// it every solve iteration — which should not grow a branch for a body-only feature.

#pragma once

#include <nrr/PatchBlendModel.h>

#include <carbon/Common.h>

#include <memory>
#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

template <class T>
class JointPatchBlendModel
{
public:
    JointPatchBlendModel() = default;
    explicit JointPatchBlendModel(std::shared_ptr<PatchBlendModel<T>> model) : m_model(std::move(model)) {}

    //! The wrapped model. Evaluation without joint skinning goes straight through this.
    const std::shared_ptr<PatchBlendModel<T>>& Model() const { return m_model; }

    /**
     * Replace the wrapped model.
     *
     * The joint channel belongs to the model it was loaded with, so it is cleared here: keeping it
     * would leave the channel describing the old model's joints while the base and regions describe
     * the new one. Call SetJointChannel/SetJointChannelFrom afterwards to install the new one.
     */
    void SetModel(std::shared_ptr<PatchBlendModel<T>> model)
    {
        m_model = std::move(model);
        m_jointRegionIndex = -1;
        m_numJoints = 0;
        m_jointNames.clear();
        m_skinWeights.resize(0, 0);
    }

    /**
     * Set the joint channel.
     *
     * @param numJoints         leading columns of the model's point cloud that are joints
     * @param jointNames        names, in the same order
     * @param jointRegionIndex  index of the region holding the joint pseudo-vertices
     * @param skinWeights       (mesh x joints) operator pulling mesh vertices with joint deltas
     */
    void SetJointChannel(int numJoints,
                         std::vector<std::string> jointNames,
                         int jointRegionIndex,
                         Eigen::SparseMatrix<T> skinWeights);

    //! Take the joint channel from an identity model that carries one (version >= 2 .pbm).
    void SetJointChannelFrom(const IdentityBlendModel<T>& identityModel);

    /**
     * Load a .pbm into a fresh PatchBlendModel and pick up its joint channel if it has one.
     *
     * This is the entry point for body/unified models: PatchBlendModel::LoadModelBinary alone
     * drops the channel, since PatchBlendModel deliberately knows nothing about joints. A version 1
     * file simply leaves the channel unset, so this is safe to use for any model.
     */
    void LoadModelBinary(const std::string& filename);

    bool HasJointChannel() const { return m_jointRegionIndex >= 0 && m_skinWeights.nonZeros() > 0; }
    int NumJoints() const { return m_numJoints; }
    const std::vector<std::string>& JointNames() const { return m_jointNames; }
    int JointRegionIndex() const { return m_jointRegionIndex; }
    const Eigen::SparseMatrix<T>& SkinWeights() const { return m_skinWeights; }

    //! As PatchBlendModel::DeformedVertices, then joint skinning on top.
    Eigen::Matrix<T, 3, -1> DeformedVertices(const typename PatchBlendModel<T>::State& state,
                                             const Eigen::VectorX<T>& vertexDeltaScales = Eigen::VectorX<T>(0)) const;

    //! As PatchBlendModel::DeformedVertices, then joint skinning on top.
    Eigen::Matrix<T, 3, -1> DeformedVertices(typename PatchBlendModel<T>::OptimizationState& state,
                                             bool updateModes = false) const;

    /**
     * Add Σ_j W(v,j)·(jointPos_j − meanJointPos_j) to each mesh vertex, so evaluated joint deltas
     * pull their skinned mesh vertices.
     *
     * @p output is the stacked [joints | mesh] point cloud as the wrapped model produced it; the
     * leading NumJoints() columns are the joints. No-op without a joint channel.
     */
    void ApplyJointSkinning(Eigen::Matrix<T, 3, -1>& output) const;

private:
    std::shared_ptr<PatchBlendModel<T>> m_model;

    //! index of the dedicated joint region (-1 if none)
    int m_jointRegionIndex = -1;

    //! number of joints in the joint channel
    int m_numJoints = 0;

    //! names of the joints, in point-cloud column order
    std::vector<std::string> m_jointNames;

    //! in-model skinning operator (mesh x joints, column-major)
    Eigen::SparseMatrix<T> m_skinWeights;
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
