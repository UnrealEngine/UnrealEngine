// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE SplitJointsReader {
protected:
    RDFAPI_MEMBER virtual ~SplitJointsReader();

public:
    /**
     * Get split joints count.
     *
     * Split joints are used by split expression function for splitting an expression into multiple expressions.
     * For example split joints would define left, right and central part of the face joints when splitting main expression
     * cornerPuller into cornerPuller_l and cornerPuller_r.
     * @return Split joints count.
     * @see SplitExpressionFunctionReader
     */
    virtual std::uint16_t getSplitJointsCount() const = 0;
    /**
     * Get joint group for given split joints.
     * @param splitJointsIndex Split joints index.
     * @return Joint group index.
     * @see JointGroupReader
     */
    virtual std::uint16_t getSplitJointsJointGroupIndex(std::uint16_t splitJointsIndex) const = 0;
    /**
     * Get split joints multiplier.
     * @param splitJointsIndex Split joints index.
     * @return Split joints multipler.
     */
    virtual float getSplitJointsMultiplier(std::uint16_t splitJointsIndex) const = 0;
    /**
     * Get split joints rotations.
     * @param splitJointsIndex Split joints index.
     * @return Split joints rotation.
     * @note Rotation is represented in rotation unit defined in the descriptor.
     * @see DescriptorReader
     */
    virtual Vector3 getSplitJointsRotation(std::uint16_t splitJointsIndex) const = 0;
};

}  // namespace rdf
