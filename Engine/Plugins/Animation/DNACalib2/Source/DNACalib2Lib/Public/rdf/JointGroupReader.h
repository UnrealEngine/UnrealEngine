// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE JointGroupReader {
protected:
    RDFAPI_MEMBER virtual ~JointGroupReader();

public:
    /**
     * Get joint group count.
     * @return Joint group count.
     */
    virtual std::uint16_t getJointGroupCount() const = 0;
    /**
     * Get joint group name.
     * @param jointGroupIndex Joint group index.
     * @return Joint group name.
     */
    virtual StringView getJointGroupName(std::uint16_t jointGroupIndex) const = 0;
    /**
     * Get array of joint indices that belong to given joint group.
     * @param jointGroupIndex Joint group index.
     * @return Array of joint indices.
     * @see JointReader
     */
    virtual ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const = 0;
};

}  // namespace rdf
