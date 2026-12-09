// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE AnimatedMapWriter {
protected:
    RDFAPI_MEMBER virtual ~AnimatedMapWriter();

public:
    /**
     * Clears animated map data.
     *
     * Single shader can have multiple animated texture maps that are activated by multiple expressions.
     * Animated map represent single expression activation of a single animated texture map that can be influenced by
     * multiple texture masks.
     *
     * Class dependencies:
     * Mesh -> Shader -> ShaderInput(s) -> TextureMapType
     * Expression -> AnimatedMap(s) --> TextureMap -> TextureMapType
     *                              |-> TextureMask(s)
     * @see ExpressionWriter
     * @see ShaderWriter
     */
    virtual void clearAnimatedMaps() = 0;
    /**
     * Set texture map index for given animated map.
     * @param animatedMapIndex Animated map index.
     * @param textureMapIndex Texture map index.
     * @see TextureMapWriter
     */
    virtual void setAnimatedMapTextureMapIndex(std::uint16_t animatedMapIndex, std::uint16_t textureMapIndex) = 0;
    /**
     * Set array of texture mask indices that belong to given animated map.
     * @param animatedMapIndex Animated map index.
     * @param textureMaskIndices Array of texture mask indices.
     * @param count Texture mask count.
     * @see TextureMaskWriter
     */
    virtual void setAnimatedMapTextureMaskIndices(std::uint16_t animatedMapIndex,
                                                  const std::uint16_t* textureMaskIndices,
                                                  std::uint16_t count) = 0;
};

}  // namespace rdf
