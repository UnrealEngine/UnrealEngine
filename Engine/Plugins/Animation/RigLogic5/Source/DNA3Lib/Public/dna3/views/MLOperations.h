// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/Types.h"
#include "dna3/types/Objects.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// One entry per ML op. `mlGraphIds` names the op's graph (null = detached);
// `types` is the op's kind, whose configuration entry (mlNetworks / mlGathers
// / mlWeightedSums / mlControlScatters / mlTransformScatters) names the op;
// `meshRegionIds` are scope and mask source; `dependencyOperationIds` are the
// ops of the same graph whose outputs feed this one, or that a Gather is
// evaluated behind.
template<class TAccess>
class MLOperations {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    MLOperations(const MLOperations<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::MLOperation;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> mlGraphIds() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<MLOperationType, TAccess>> types() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> meshRegionIds() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> dependencyOperationIds() const;

private:
    template<class>
    friend class MLOperations;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER MLOperations(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL MLOperations<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL MLOperations<ReadOnly>;

}  // namespace dna3
