// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE TextureMaskWriter {
protected:
    RDFAPI_MEMBER virtual ~TextureMaskWriter();

public:
    /**
     * Clears texture mask data.
     *
     * Texture masks are used in shaders to mask a specific region of the mesh in animated maps setup, used for wrinkles and
     * blood flow.
     */
    virtual void clearTextureMasks() = 0;
    /**
     * Set texture mask name.
     * @param textureMaskIndex Texture mask index.
     * @param name Texture mask name.
     * @note Texture mask name has to be unique.
     */
    virtual void setTextureMaskName(std::uint16_t textureMaskIndex, const char* name) = 0;
};

}  // namespace rdf
