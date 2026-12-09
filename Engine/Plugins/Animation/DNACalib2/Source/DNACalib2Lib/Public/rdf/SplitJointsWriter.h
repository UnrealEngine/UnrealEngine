// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE SplitJointsWriter {
protected:
    RDFAPI_MEMBER virtual ~SplitJointsWriter();

public:
    /**
     * Clears split joints data.
     *
     * Split joints are used by split expression function for splitting an expression into multiple expressions.
     * For example split joints would define left, right and central part of the face joints when splitting main expression
     * cornerPuller into cornerPuller_l and cornerPuller_r.
     * @return Split joints count.
     * @see SplitExpressionFunctionWriter
     */
    virtual void clearSplitJoints() = 0;
    /**
     * Set joint group for given split joints.
     * @param splitJointsIndex Split joints index.
     * @param jointGroupIndex Joint group index.
     * @see JointGroupWriter
     */
    virtual void setSplitJointsJointGroupIndex(std::uint16_t splitJointsIndex, std::uint16_t jointGroupIndex) = 0;
    /**
     * Set split joints multiplier.
     * @param splitJointsIndex Split joints index.
     * @param multiplier Split joints multipler.
     */
    virtual void setSplitJointsMultiplier(std::uint16_t splitJointsIndex, float multiplier) = 0;
    /**
     * Set split joints rotations.
     * @param splitJointsIndex Split joints index.
     * @param rotation Split joints rotation.
     * @note Rotation is represented in rotation unit defined in the descriptor.
     * @see DescriptorWriter
     */
    virtual void setSplitJointsRotation(std::uint16_t splitJointsIndex, Vector3 rotation) = 0;
};

}  // namespace rdf
