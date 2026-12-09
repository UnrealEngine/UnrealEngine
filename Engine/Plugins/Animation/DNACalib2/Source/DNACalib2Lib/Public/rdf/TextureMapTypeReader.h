// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE TextureMapTypeReader {
protected:
    RDFAPI_MEMBER virtual ~TextureMapTypeReader();

public:
    /**
     * Get texture map type count.
     *
     * Texture map type is used to define different texture types such as color, normal, specular, ambient occlusion, etc.
     * @return Texture map type count.
     */
    virtual std::uint16_t getTextureMapTypeCount() const = 0;
    /**
     * Get texture map type name.
     * @param mapTypeIndex Texture map type index.
     * @return Texture map type name.
     */
    virtual StringView getTextureMapTypeName(std::uint16_t mapTypeIndex) const = 0;
};

}  // namespace rdf
