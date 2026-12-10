// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/types/Objects.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// Singleton identity table of texture instances; each binds to a
// `TextureMapType` slot, and `isBaseFlags` distinguish base textures from
// expression-driven overrides.
template<class TAccess>
class TextureMaps {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    TextureMaps(const TextureMaps<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::TextureMap;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> textureMapTypeIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<std::uint8_t, TAccess>> isBaseFlags() const;

private:
    template<class>
    friend class TextureMaps;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit TextureMaps(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL TextureMaps<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL TextureMaps<ReadOnly>;

}  // namespace dna3
