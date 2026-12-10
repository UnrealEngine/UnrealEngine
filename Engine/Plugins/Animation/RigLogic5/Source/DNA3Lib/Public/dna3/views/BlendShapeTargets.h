// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/views/BlendShapeTargetProxy.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>

#include <cstdint>

namespace dna3 {

struct BlendShapeTarget;

// Per-unit-id view of `BlendShapeTargetsUnit`: one entry per mesh, holding
// that mesh's targets for every active channel.
template<class TAccess>
class BlendShapeTargets {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    BlendShapeTargets(const BlendShapeTargets<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Proxy<AccessAs<BlendShapeTarget, TAccess>>> targets() const;

private:
    template<class>
    friend class BlendShapeTargets;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER BlendShapeTargets(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL BlendShapeTargets<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL BlendShapeTargets<ReadOnly>;

}  // namespace dna3
