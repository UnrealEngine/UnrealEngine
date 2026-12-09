// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE MixRegionReader {
protected:
    RDFAPI_MEMBER virtual ~MixRegionReader();

public:
    /**
     * Get mix region count.
     *
     * For purposes of mixing multiple rigs, rigs are divided into mixing regions.
     * Each joint can belong to multiple mixing regions, but in practice it's usually just one. Sum of weights
     * across all regions that one joint belongs to is always equal to 1.0.
     * Each mesh vertex can belong to multiple mixing regions. Sum of weights across all regions that one vertex
     * belongs to is always equal to 1.0.
     * @return Mix regions count.
     */
    virtual std::uint16_t getMixRegionCount() const = 0;
    /**
     * Get mix region name.
     * @param mixRegionIndex Mix region index.
     * @return Mix region name.
     */
    virtual StringView getMixRegionName(std::uint16_t mixRegionIndex) const = 0;
    /**
     * Get array of joint indices that belong to the given mix region.
     * @param mixRegionIndex Mix region index.
     * @return Array of joint indices.
     * @see JointReader
     */
    virtual ConstArrayView<std::uint16_t> getMixRegionJointIndices(std::uint16_t mixRegionIndex) const = 0;
    /**
     * Get array of joint weights for given mix region.
     * @param mixRegionIndex Mix region index.
     * @return Array of joint weights.
     */
    virtual ConstArrayView<float> getMixRegionJointWeights(std::uint16_t mixRegionIndex) const = 0;
    /**
     * Get array of split map indices for given mix region.
     * @param mixRegionIndex Mix region index.
     * @return Array of split maps indices.
     * @see SplitMapReader
     */
    virtual ConstArrayView<std::uint16_t> getMixRegionSplitMapIndices(std::uint16_t mixRegionIndex) const = 0;
};

}  // namespace rdf
