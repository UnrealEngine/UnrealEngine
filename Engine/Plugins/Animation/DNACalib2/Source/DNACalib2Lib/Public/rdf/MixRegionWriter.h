// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE MixRegionWriter {
protected:
    RDFAPI_MEMBER virtual ~MixRegionWriter();

public:
    /**
     * Clears mix regions data.
     *
     * For purposes of mixing multiple rigs, rigs are divided into mixing regions.
     * Each joint can belong to multiple mixing regions, but in practice it's usually just one. Sum of weights
     * across all regions that one joint belongs to is always equal to 1.0.
     * Each mesh vertex can belong to multiple mixing regions. Sum of weights across all regions that one vertex
     * belongs to is always equal to 1.0.
     */
    virtual void clearMixRegions() = 0;
    /**
     * Set mix region name.
     * @param mixRegionIndex Mix region index.
     * @param name Mix region name.
     * @note Mix region name has to be unique.
     */
    virtual void setMixRegionName(std::uint16_t mixRegionIndex, const char* name) = 0;
    /**
     * Set array of joint indices that belong to the given mix region.
     * @param mixRegionIndex Mix region index.
     * @param jointIndices Array of joint indices.
     * @param count Joint indices count.
     * @see JointWriter
     */
    virtual void setMixRegionJointIndices(std::uint16_t mixRegionIndex,
                                          const std::uint16_t* jointIndices,
                                          std::uint16_t count) = 0;
    /**
     * Set array of joint weights for given mix region.
     * @param mixRegionIndex Mix region index.
     * @param jointWeights Array of joint weights.
     * @param count Joint weights count.
     */
    virtual void setMixRegionJointWeights(std::uint16_t mixRegionIndex, const float* jointWeights, std::uint16_t count) = 0;
    /**
     * Set array of split map indices for given mix region.
     * @param mixRegionIndex Mix region index.
     * @param splitMapIndices Array of split maps indices.
     * @param count Split map indices count.
     * @see SplitMapReader
     */
    virtual void setMixRegionSplitMapIndices(std::uint16_t mixRegionIndex,
                                             const std::uint16_t* splitMapIndices,
                                             std::uint16_t count) = 0;
};

}  // namespace rdf
