// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

namespace dna3 {

// Singleton view of `PartMemberRolesUnit`: `memberIds()` and `partRoleIds()`
// are parallel to `partIds()`, one entry per role a member carries.
template<class TAccess>
class PartMemberRoles {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    PartMemberRoles(const PartMemberRoles<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> partIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> memberIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> partRoleIds() const;

private:
    template<class>
    friend class PartMemberRoles;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit PartMemberRoles(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL PartMemberRoles<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL PartMemberRoles<ReadOnly>;

}  // namespace dna3
