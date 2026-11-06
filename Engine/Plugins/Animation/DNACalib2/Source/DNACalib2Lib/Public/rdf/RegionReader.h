// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE RegionReader {
protected:
    RDFAPI_MEMBER virtual ~RegionReader();

public:
    /**
     * Get region count.
     * @return Region count.
     */
    virtual std::uint16_t getRegionCount() const = 0;
    /**
     * Get region name.
     * @param RegionIndex Region index.
     * @return Region name.
     */
    virtual StringView getRegionName(std::uint16_t regionIndex) const = 0;
    /**
     * Get array of joint indices that belong to given region.
     * @param RegionIndex Region index.
     * @return Array of joint indices.
     * @see JointReader
     */
    virtual ConstArrayView<std::uint16_t> getRegionJointIndices(std::uint16_t regionIndex) const = 0;
};

}  // namespace rdf
