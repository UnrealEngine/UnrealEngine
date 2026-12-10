// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/views/MLWeightedSumProxy.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>

#include <cstdint>

namespace dna3 {

struct MLWeightedSum;

// Per-unit-id view of `MLWeightedSumUnit`: one `MLWeightedSum` entry per
// WeightedSum operation, keyed by the entry's mlOperationId.
template<class TAccess>
class MLWeightedSums {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    MLWeightedSums(const MLWeightedSums<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Proxy<AccessAs<MLWeightedSum, TAccess>>> weightedSums() const;

private:
    template<class>
    friend class MLWeightedSums;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER MLWeightedSums(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL MLWeightedSums<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL MLWeightedSums<ReadOnly>;

}  // namespace dna3
