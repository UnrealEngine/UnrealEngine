// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/Types.h"
#include "dna3/types/Objects.h"

#include <tdm/Vec.h>

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// Per-unit-id view of the JointIdTable + DeltaBlock unit pair.
template<class TAccess>
class Joints {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    Joints(const Joints<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    // Every id table's objectType() is the ObjectType its ids() column
    // assigns; ObjectTypeGuards.cpp static_asserts pin agreement with the
    // schema.
    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::Joint;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    // Self-reference marks a root joint.
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> parentIds() const;

    // The payload is a contiguous 3N-float slab for bulk consumers.
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<tdm::fvec3, TAccess>> neutralTranslations() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<tdm::fvec4, TAccess>> neutralRotations() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<tdm::fvec3, TAccess>> neutralScales() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<JointAttribute3, TAccess>> neutralTranslationAttributes() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<JointAttribute4, TAccess>> neutralRotationAttributes() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<JointAttribute3, TAccess>> neutralScaleAttributes() const;

private:
    template<class>
    friend class Joints;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER Joints(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL Joints<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL Joints<ReadOnly>;

}  // namespace dna3
