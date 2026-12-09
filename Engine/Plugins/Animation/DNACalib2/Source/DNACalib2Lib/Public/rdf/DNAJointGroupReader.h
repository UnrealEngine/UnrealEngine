// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE DNAJointGroupReader {
protected:
    RDFAPI_MEMBER virtual ~DNAJointGroupReader();

public:
    /**
     * Get DNA joint group count.
     * @return Joint group count.
     */
    virtual std::uint16_t getDNAJointGroupCount() const = 0;
    /**
     * Get DNA joint group name.
     * @param dnaJointGroupIndex Joint group index.
     * @return Joint group name.
     */
    virtual StringView getDNAJointGroupName(std::uint16_t dnaJointGroupIndex) const = 0;
    /**
     * Get array of joint indices that belong to given DNA joint group.
     * @param dnaJointGroupIndex Joint group index.
     * @return Array of joint indices.
     * @see JointReader
     */
    virtual ConstArrayView<std::uint16_t> getDNAJointGroupJointIndices(std::uint16_t dnaJointGroupIndex) const = 0;
};

}  // namespace rdf
