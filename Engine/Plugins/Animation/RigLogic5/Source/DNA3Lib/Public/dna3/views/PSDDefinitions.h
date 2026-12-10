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

// Singleton (unit id 0) identity table of PSD definitions with the
// parallel ExpressionPhase triplet: complex (the combination shape),
// target (the desired result) and corrective (target - complex). Static
// topology only.
template<class TAccess>
class PSDDefinitions {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    PSDDefinitions(const PSDDefinitions<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::PSDDefinition;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> complexExpressionPhaseIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> targetExpressionPhaseIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> correctiveExpressionPhaseIds() const;

private:
    template<class>
    friend class PSDDefinitions;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit PSDDefinitions(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL PSDDefinitions<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL PSDDefinitions<ReadOnly>;

}  // namespace dna3
