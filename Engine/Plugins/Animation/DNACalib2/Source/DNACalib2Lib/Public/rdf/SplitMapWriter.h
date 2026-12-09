// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE SplitMapWriter {
protected:
    RDFAPI_MEMBER virtual ~SplitMapWriter();

public:
    /**
     * Clears split map data.
     *
     * Split maps are used by split expression function for splitting an expression into multiple expressions.
     * For example, a split map would define left, right and central part of face vertices when splitting main expression
     * cornerPuller into cornerPuller_l and cornerPuller_r.
     * @see SplitExpressionFunctionWriter
     */
    virtual void clearSplitMaps() = 0;
    /**
     * Set split map name.
     * @param splitMapIndex Split map index.
     * @param name Split map name.
     * @note Split map name has to be unique.
     */
    virtual void setSplitMapName(std::uint16_t splitMapIndex, const char* name) = 0;
    /**
     * Set mesh index for given split map.
     * @param splitMapIndex Split map index.
     * @param meshIndex Mesh index.
     * @see MeshWriter
     */
    virtual void setSplitMapMeshIndex(std::uint16_t splitMapIndex, std::uint16_t meshIndex) = 0;
    /**
     * Set array of split map weights per vertex that belong to given split map.
     * @param splitMapIndex Split map index.
     * @param weights Array of split map weights.
     * @param count Weight count.
     */
    virtual void setSplitMapWeights(std::uint16_t splitMapIndex, const float* weights, std::uint32_t count) = 0;
};

}  // namespace rdf
