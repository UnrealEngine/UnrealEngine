// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE TextureMapTypeWriter {
protected:
    RDFAPI_MEMBER virtual ~TextureMapTypeWriter();

public:
    /**
     * Clears texture map type data.
     *
     * Texture map type is used to define different texture types such as color, normal, specular, ambient occlusion, etc.
     */
    virtual void clearTextureMapTypes() = 0;
    /**
     * Set texture map type name.
     * @param mapTypeIndex Texture map type index.
     * @param name Texture map type name.
     * @note Texture map type name has to be unique.
     */
    virtual void setTextureMapTypeName(std::uint16_t mapTypeIndex, const char* name) = 0;
};

}  // namespace rdf
