// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/RBF.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE RBFSolverWriter {
protected:
    RDFAPI_MEMBER virtual ~RBFSolverWriter();

public:
    /**
     * Clear all rbf solvers.
     */
    virtual void clearRBFSolvers() = 0;
    /**
     * Set RBF solver name.
     * @param solverIndex Solver index.
     * @param solverName Solver name.
     */
    virtual void setRBFSolverName(std::uint16_t solverIndex, const char* name) = 0;
    /**
     * Set the type of RBF solver.
     * @param solverIndex Solver index.
     * @param solverType Solver type.
     */
    virtual void setRBFSolverType(std::uint16_t solverIndex, RBFSolverType solverType) = 0;
    /**
     * Set the distance method of RBF solver.
     * @param solverIndex Solver index.
     * @param distanceMethod Distance method of RBF solver.
     */
    virtual void setRBFSolverDistanceMethod(std::uint16_t solverIndex, RBFDistanceMethod distanceMethod) = 0;
    /**
     * Set the function type of RBF solver.
     * @param solverIndex Solver index.
     * @param functionType Function type of RBF solver.
     */
    virtual void setRBFSolverFunctionType(std::uint16_t solverIndex, RBFFunctionType functionType) = 0;
    /**
     * Set the joint indices whose attribute values are fed into the RBF solver as inputs.
     * @param solverIndex Solver index.
     * @param jointIndices Array of joint indices.
     * @param count Number of joint indices in array.
     */
    virtual void setRBFSolverInputJointIndices(std::uint16_t solverIndex,
                                               const std::uint16_t* jointIndices,
                                               std::uint16_t count) = 0;
    /**
     * Set the joint attribute for each joint index fed into the RBF solver as inputs.
     * Each attribute is paired with a joint index returned by the @setRBFSolverInputJointIndices API.
     * @param solverIndex Solver index.
     * @param jointAttributes List of joint attributes.
     * @param count Number of joint attributes in array.
     */
    virtual void setRBFSolverInputJointAttributes(std::uint16_t solverIndex,
                                                  const JointAttributeType* jointAttributes,
                                                  std::uint16_t count) = 0;
    /**
     * Set the desired representation of joint attributes for each joint index fed into the RBF solver as inputs.
     * Each attribute representation is paired with the attribute type under the same index returned by the
     * @getRBFSolverInputJointAttributes API, e.g.: JointAttributeTypes:           [Translation, Translation, Rotation,
     * Rotation,   Scale ] JointAttributeRepresentations: [Vector,      Vector,      Quaternion, Quaternion, Vector]
     * @param solverIndex Solver index.
     * @param jointAttributeRepresentations List of joint attribute representations.
     * @param count Number of joint attribute representations in array.
     */
    virtual void setRBFSolverInputJointAttributeRepresentations(std::uint16_t solverIndex,
                                                                const JointAttributeRepresentation* jointAttributeRepresentations,
                                                                std::uint16_t count) = 0;
    /**
     * Set the RBF pose indices for which outputs are calculated by the RBF solver.
     * @param solverIndex Solver index.
     * @param jointIndices Array of pose indices.
     * @param count Number of pose indices in array.
     */
    virtual void setRBFSolverOutputPoseIndices(std::uint16_t solverIndex,
                                               const std::uint16_t* poseIndices,
                                               std::uint16_t count) = 0;
};

class RDFAPI_TYPE RBFPoseWriter {
protected:
    RDFAPI_MEMBER virtual ~RBFPoseWriter();

public:
    /**
     * Clear RBF poses.
     */
    virtual void clearRBFPoses() = 0;
    /**
     * Set RBF pose name.
     * @param poseIndex Pose index.
     * @param name Pose name.
     */
    virtual void setRBFPoseName(std::uint16_t poseIndex, const char* name) = 0;
    /**
     * Additional raw controls that users are able to use as extra multipliers to affect the output of each RBF pose.
     * When the RBF solver calculates the output for an individual pose, this output is additionally multiplied by the
     * product of all raw control values that this list specifies. If no raw controls are specified, the output is
     * forwarded as-is from the solver without modification.
     * @param poseIndex Pose index.
     * @param rawControlIndices Array of raw control indices.
     * @param count Number of raw control indices in array.
     */
    virtual void setRBFPoseInputRawControlIndices(std::uint16_t poseIndex,
                                                  const std::uint16_t* rawControlIndices,
                                                  std::uint16_t count) = 0;
    /**
     * Expression indices which are driven by the RBF pose.
     * An RBF pose will have its weight calculated by the RBF solver. This weight is multiplied by the above described
     * product of raw controls (optionally), and finally distributed to one or multiple expressions that are driven by
     * the RBF pose (there is also an additional multiplier present in DNAs that is set for each expression index from
     * this list).
     * @param poseIndex Pose index.
     * @param expressionIndices Array of expression indices.
     * @param count Number of expression indices in array.
     */
    virtual void setRBFPoseOutputExpressionIndices(std::uint16_t poseIndex,
                                                   const std::uint16_t* expressionIndices,
                                                   std::uint16_t count) = 0;
};

}  // namespace rdf
