// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/Types.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// Per-unit-id editor-only mirror metadata: `mirrorJointIds` (self-reference
// when unpaired) and `sides`, entries keyed by the `jointIds` owner column
// (all columns authored at the same length).
template<class TAccess>
class JointSymmetries {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    JointSymmetries(const JointSymmetries<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> jointIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> mirrorJointIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<SymmetrySide, TAccess>> sides() const;

private:
    template<class>
    friend class JointSymmetries;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER JointSymmetries(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL JointSymmetries<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL JointSymmetries<ReadOnly>;

}  // namespace dna3
