// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE AnimatedMapReader {
protected:
    RDFAPI_MEMBER virtual ~AnimatedMapReader();

public:
    /**
     * Get animated map count.
     *
     * Single shader can have multiple animated texture maps that are activated by multiple expressions.
     * Animated map represents single expression activation of a single animated texture map that can be influenced by
     * multiple texture masks.
     *
     * Class dependencies:
     * Mesh -> Shader -> ShaderInput(s) -> TextureMapType
     * Expression -> AnimatedMap(s) --> TextureMap -> TextureMapType
     *                              |-> TextureMask(s)
     * @return Animated map count.
     * @see ExpressionReader
     * @see ShaderReader
     */
    virtual std::uint16_t getAnimatedMapCount() const = 0;
    /**
     * Get texture map index for given animated map.
     * @param animatedMapIndex Animated map index.
     * @return Texture map index.
     * @see TextureMapReader
     */
    virtual std::uint16_t getAnimatedMapTextureMapIndex(std::uint16_t animatedMapIndex) const = 0;
    /**
     * Get array of texture mask indices that belong to given animated map.
     * @param animatedMapIndex Animated map index.
     * @return Array of texture mask indices.
     * @see TextureMaskReader
     */
    virtual ConstArrayView<std::uint16_t> getAnimatedMapTextureMaskIndices(std::uint16_t animatedMapIndex) const = 0;
};

}  // namespace rdf
