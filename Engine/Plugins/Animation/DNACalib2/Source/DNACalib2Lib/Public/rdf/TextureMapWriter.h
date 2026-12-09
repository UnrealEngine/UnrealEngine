// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE TextureMapWriter {
protected:
    RDFAPI_MEMBER virtual ~TextureMapWriter();

public:
    /**
     * Clears texture map data.
     *
     * Texture maps are used in shader setup.
     */
    virtual void clearTextureMaps() = 0;
    /**
     * Set texture map name.
     * @param textureMapIndex Texture map index.
     * @param name Texture map name.
     * @note Texture map name has to be unique.
     */
    virtual void setTextureMapName(std::uint16_t textureMapIndex, const char* name) = 0;
    /**
     * Set texture map type for given texture map.
     * @param textureMapIndex Texture map index.
     * @param textureMapTypeIndex Texture map type index.
     * @see TextureMapTypeWriter
     */
    virtual void setTextureMapTypeIndex(std::uint16_t textureMapIndex, std::uint16_t textureMapTypeIndex) = 0;
    /**
     * Set indication if texture map is a base map.
     *
     * Texture map is a base map if it represents texture in the neutral expression.
     * Texture maps that are not base maps are called animated maps.
     * Animated color maps are usually called blood flow, while animated normals are usually called wrinkle maps.
     * @param textureMapIndex Texture map index.
     * @param isBase Boolean indicating if texture map is a base map.
     */
    virtual void setTextureMapBase(std::uint16_t textureMapIndex, bool isBase) = 0;
};

}  // namespace rdf
