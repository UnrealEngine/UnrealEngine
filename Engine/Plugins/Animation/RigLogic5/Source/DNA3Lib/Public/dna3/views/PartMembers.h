// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// Singleton view of `PartMembersUnit`: `objectTypes()` and `memberIds()` are
// parallel to `partIds()`, one entry per (part, object type) listing.
template<class TAccess>
class PartMembers {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    PartMembers(const PartMembers<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> partIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::ObjectType, TAccess>> objectTypes() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> memberIds() const;

private:
    template<class>
    friend class PartMembers;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit PartMembers(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL PartMembers<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL PartMembers<ReadOnly>;

}  // namespace dna3
