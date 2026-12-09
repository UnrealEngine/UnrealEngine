// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE SplitMapReader {
protected:
    RDFAPI_MEMBER virtual ~SplitMapReader();

public:
    /**
     * Get split map count.
     *
     * Split maps are used by split expression function for splitting an expression into multiple expressions.
     * For example, a split map would define left, right and central part of face vertices when splitting main expression
     * cornerPuller into cornerPuller_l and cornerPuller_r.
     * @return Split map count.
     * @see SplitExpressionFunctionReader
     */
    virtual std::uint16_t getSplitMapCount() const = 0;
    /**
     * Get split map name.
     * @param splitMapIndex Split map index.
     * @return Split map name.
     */
    virtual StringView getSplitMapName(std::uint16_t splitMapIndex) const = 0;
    /**
     * Get mesh index for given split map.
     * @param splitMapIndex Split map index.
     * @return Mesh index.
     * @see MeshReader
     */
    virtual std::uint16_t getSplitMapMeshIndex(std::uint16_t splitMapIndex) const = 0;
    /**
     * Get array of split map weights per vertex that belong to the given split map.
     * @param splitMapIndex Split map index.
     * @return Array of split map weights.
     */
    virtual ConstArrayView<float> getSplitMapWeights(std::uint16_t splitMapIndex) const = 0;
};

}  // namespace rdf
