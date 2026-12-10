// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/views/SplitMapMaskProxy.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>

#include <cstdint>

namespace dna3 {

struct SplitMapMask;

// Per-unit-id view of `SplitMapMaskUnit`: the masks of the meshes whose entry
// sits at that unit id; entries are scanned linearly by either PID.
template<class TAccess>
class SplitMapMasks {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    SplitMapMasks(const SplitMapMasks<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Proxy<AccessAs<SplitMapMask, TAccess>>> masks() const;

private:
    template<class>
    friend class SplitMapMasks;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER SplitMapMasks(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL SplitMapMasks<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL SplitMapMasks<ReadOnly>;

}  // namespace dna3
