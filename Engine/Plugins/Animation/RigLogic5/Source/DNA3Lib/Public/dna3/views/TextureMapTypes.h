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

// Singleton identity table of semantic texture slot types ("BaseColor",
// "Normal", ...); free-form per rig, no standard list.
template<class TAccess>
class TextureMapTypes {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    TextureMapTypes(const TextureMapTypes<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::TextureMapType;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

private:
    template<class>
    friend class TextureMapTypes;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit TextureMapTypes(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL TextureMapTypes<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL TextureMapTypes<ReadOnly>;

}  // namespace dna3
