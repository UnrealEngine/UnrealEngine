// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE JointGroupWriter {
protected:
    RDFAPI_MEMBER virtual ~JointGroupWriter();

public:
    /**
     * Clears joint group data.
     */
    virtual void clearJointGroups() = 0;
    /**
     * Set joint group name.
     * @param jointGroupIndex Joint group index.
     * @param name Joint group name.
     * @note Joint group name has to be unique.
     */
    virtual void setJointGroupName(std::uint16_t jointGroupIndex, const char* name) = 0;
    /**
     * Set array of joint indices that belong to given joint group.
     * @param jointGroupIndex Joint group index.
     * @param jointIndices Array of joint indices.
     * @param count Joints count.
     * @see JointWriter
     */
    virtual void setJointGroupJointIndices(std::uint16_t jointGroupIndex,
                                           const std::uint16_t* jointIndices,
                                           std::uint16_t count) = 0;
};

}  // namespace rdf
