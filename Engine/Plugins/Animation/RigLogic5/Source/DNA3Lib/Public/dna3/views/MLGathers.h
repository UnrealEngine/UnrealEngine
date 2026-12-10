// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/views/MLGatherProxy.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>

#include <cstdint>

namespace dna3 {

struct MLGather;

// Per-unit-id view of `MLGatherUnit`: one `MLGather` entry per Gather operation,
// keyed by the entry's mlOperationId.
template<class TAccess>
class MLGathers {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    MLGathers(const MLGathers<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Proxy<AccessAs<MLGather, TAccess>>> gathers() const;

private:
    template<class>
    friend class MLGathers;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER MLGathers(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL MLGathers<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL MLGathers<ReadOnly>;

}  // namespace dna3
