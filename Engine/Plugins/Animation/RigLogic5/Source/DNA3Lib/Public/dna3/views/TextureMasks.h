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

// Singleton identity table of named activation regions, referenced from
// `AnimatedMaps::textureMaskIds`.
template<class TAccess>
class TextureMasks {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    TextureMasks(const TextureMasks<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::TextureMask;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

private:
    template<class>
    friend class TextureMasks;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit TextureMasks(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL TextureMasks<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL TextureMasks<ReadOnly>;

}  // namespace dna3
