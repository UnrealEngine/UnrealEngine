// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE RegionWriter {
protected:
    RDFAPI_MEMBER virtual ~RegionWriter();

public:
    /**
     * Clears region data.
     */
    virtual void clearRegions() = 0;
    /**
     * Set region name.
     * @param regionIndex Region index.
     * @param name Region name.
     * @note Region name has to be unique.
     */
    virtual void setRegionName(std::uint16_t regionIndex, const char* name) = 0;
    /**
     * Set array of joint indices that belong to given region.
     * @param regionIndex Region index.
     * @param jointIndices Array of joint indices.
     * @param count Joints count.
     * @see JointWriter
     */
    virtual void setRegionJointIndices(std::uint16_t regionIndex, const std::uint16_t* jointIndices, std::uint16_t count) = 0;
};

}  // namespace rdf
