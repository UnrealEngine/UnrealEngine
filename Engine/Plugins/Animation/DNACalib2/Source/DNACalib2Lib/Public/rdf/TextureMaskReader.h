// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Defs.h"
#include "rdf/types/Aliases.h"

#include <cstdint>

namespace rdf {

class RDFAPI_TYPE TextureMaskReader {
protected:
    RDFAPI_MEMBER virtual ~TextureMaskReader();

public:
    /**
     * Get texture mask count.
     *
     * Texture masks are used in shaders to mask a specific region of the mesh in animated maps setup, used for wrinkles and
     * blood flow.
     * @return Texture mask count.
     */
    virtual std::uint16_t getTextureMaskCount() const = 0;
    /**
     * Get texture mask name.
     * @param textureMaskIndex Texture mask index.
     * @return Texture mask name.
     */
    virtual StringView getTextureMaskName(std::uint16_t textureMaskIndex) const = 0;
};

}  // namespace rdf
