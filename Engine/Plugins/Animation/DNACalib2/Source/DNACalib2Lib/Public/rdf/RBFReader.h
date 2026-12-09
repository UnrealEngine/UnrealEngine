// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/RBF.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE RBFSolverReader {
protected:
    RDFAPI_MEMBER virtual ~RBFSolverReader();

public:
    /**
     * Get RBF solver count.
     * @return RBF solver count.
     */
    virtual std::uint16_t getRBFSolverCount() const = 0;
    /**
     * Get RBF solver name.
     * @param solverIndex Solver index.
     * @return Solver name.
     */
    virtual StringView getRBFSolverName(std::uint16_t solverIndex) const = 0;
    /**
     * Get the type of RBF solver.
     * @param solverIndex
     *     A RBF solver's position in the zero-indexed array of RBF solvers.
     * @warning
     *     solverIndex must be less than the value returned by getRBFSolverCount.
     * @note
     *     The Interpolative solver boasts smoother blending, whereas the additive solver,
     *     although needing more targets, provides more precise control over each target's influence.
     * @return RBF solver type.
     */
    virtual RBFSolverType getRBFSolverType(std::uint16_t solverIndex) const = 0;
    /**
     * Get the distance method of RBF solver.
     * @param solverIndex
     *     A RBF solver's position in the zero-indexed array of RBF solvers.
     * @warning
     *    solverIndex must be less than the value returned by getRBFSolverCount.
     * @return Distance method of RBF solver.
     */
    virtual RBFDistanceMethod getRBFSolverDistanceMethod(std::uint16_t solverIndex) const = 0;
    /**
     * Get the function type of RBF solver.
     * @param solverIndex
     *     A RBF solver's position in the zero-indexed array of RBF solvers.
     * @warning
     *    solverIndex must be less than the value returned by getRBFSolverCount.
     * @return Function type of RBF solver.
     */
    virtual RBFFunctionType getRBFSolverFunctionType(std::uint16_t solverIndex) const = 0;
    /**
     * Get the joint indices whose attribute values are fed into the RBF solver as inputs.
     * @param solverIndex
     *     A RBF solver's position in the zero-indexed array of RBF solvers.
     * @warning
     *    solverIndex must be less than the value returned by getRBFSolverCount.
     * @return List of joint indices.
     */
    virtual ConstArrayView<std::uint16_t> getRBFSolverInputJointIndices(std::uint16_t solverIndex) const = 0;
    /**
     * Get the joint attribute for each joint index fed into the RBF solver as inputs.
     * Each attribute is paired with a joint index returned by the @getRBFSolverInputJointIndices API.
     * @param solverIndex
     *     A RBF solver's position in the zero-indexed array of RBF solvers.
     * @warning
     *    solverIndex must be less than the value returned by getRBFSolverCount.
     * @return List of joint attributes.
     */
    virtual ConstArrayView<JointAttributeType> getRBFSolverInputJointAttributes(std::uint16_t solverIndex) const = 0;
    /**
     * Get the desired representation of joint attributes for each joint index fed into the RBF solver as inputs.
     * Each attribute representation is paired with the attribute type under the same index returned by the
     * @getRBFSolverInputJointAttributes API, e.g.: JointAttributeTypes:           [Translation, Translation, Rotation,
     * Rotation,   Scale ] JointAttributeRepresentations: [Vector,      Vector,      Quaternion, Quaternion, Vector]
     * @param solverIndex
     *     A RBF solver's position in the zero-indexed array of RBF solvers.
     * @warning
     *    solverIndex must be less than the value returned by getRBFSolverCount.
     * @return List of joint attributes representations.
     */
    virtual ConstArrayView<JointAttributeRepresentation> getRBFSolverInputJointAttributeRepresentations(
        std::uint16_t solverIndex) const = 0;
    /**
     * Get the RBF pose indices for which outputs are calculated by the RBF solver.
     * @see RBFPoseReader
     * @param solverIndex
     *     A RBF solver's position in the zero-indexed array of RBF solvers.
     * @warning
     *    solverIndex must be less than the value returned by getRBFSolverCount.
     * @return List of pose indices.
     */
    virtual ConstArrayView<std::uint16_t> getRBFSolverOutputPoseIndices(std::uint16_t solverIndex) const = 0;
};

class RDFAPI_TYPE RBFPoseReader {
protected:
    RDFAPI_MEMBER virtual ~RBFPoseReader();

public:
    /**
     * Get RBF pose count.
     * @return RBF pose count.
     */
    virtual std::uint16_t getRBFPoseCount() const = 0;
    /**
     * Get RBF pose name.
     * @param poseIndex Pose index.
     * @return Pose name.
     */
    virtual StringView getRBFPoseName(std::uint16_t poseIndex) const = 0;
    /**
     * Additional raw controls that users are able to use as extra multipliers to affect the output of each RBF pose.
     * When the RBF solver calculates the output for an individual pose, this output is additionally multiplied by the
     * product of all raw control values that this list specifies. If no raw controls are specified, the output is
     * forwarded as-is from the solver without modification.
     * @param poseIndex Pose index.
     * @return The list of raw control indices.
     */
    virtual ConstArrayView<std::uint16_t> getRBFPoseInputRawControlIndices(std::uint16_t poseIndex) const = 0;
    /**
     * Expression indices which are driven by the RBF pose.
     * An RBF pose will have its weight calculated by the RBF solver. This weight is multiplied by the above described
     * product of raw controls (optionally), and finally distributed to one or multiple expressions that are driven by
     * the RBF pose (there is also an additional multiplier present in DNAs that is set for each expression index from
     * this list).
     * @param poseIndex Pose index.
     * @return The list of expression indices.
     */
    virtual ConstArrayView<std::uint16_t> getRBFPoseOutputExpressionIndices(std::uint16_t poseIndex) const = 0;
};

}  // namespace rdf
