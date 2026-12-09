// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE TextureMapReader {
protected:
    RDFAPI_MEMBER virtual ~TextureMapReader();

public:
    /**
     * Get texture map count.
     *
     * Texture maps are used in shader setup.
     * @return Texture map count.
     */
    virtual std::uint16_t getTextureMapCount() const = 0;
    /**
     * Get texture map name.
     * @param textureMapIndex Texture map index.
     * @return Texture map name.
     */
    virtual StringView getTextureMapName(std::uint16_t textureMapIndex) const = 0;
    /**
     * Get texture map type for given texture map.
     * @param textureMapIndex Texture map index.
     * @return Texture map type index.
     * @see TextureMapTypeReader
     */
    virtual std::uint16_t getTextureMapTypeIndex(std::uint16_t textureMapIndex) const = 0;
    /**
     * Get indication if texture map is a base map.
     *
     * Texture map is a base map if it represents texture in the neutral expression.
     * Texture maps that are not base maps are called animated maps.
     * Animated color maps are usually called blood flow, while animated normals are usually called wrinkle maps.
     * @param textureMapIndex Texture map index.
     * @return Boolean indicating if texture map is a base map.
     */
    virtual bool getTextureMapBase(std::uint16_t textureMapIndex) const = 0;
};

}  // namespace rdf
