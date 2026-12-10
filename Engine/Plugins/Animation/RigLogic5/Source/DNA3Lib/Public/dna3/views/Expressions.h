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

// Singleton (unit id 0) identity table of expressions. `expressionPhaseIds[ord]` are
// the ExpressionPhase PIDs the expression owns, in sequence order (one for
// the common single-phase expression); an expression's VALUE surface -
// exported name and flag, driving control, function, activations, regions
// - lives per phase (`ExpressionPhases`), and every value reference names
// a phase.
template<class TAccess>
class Expressions {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    Expressions(const Expressions<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::Expression;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<ExpressionType, TAccess>> types() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> expressionPhaseIds() const;

private:
    template<class>
    friend class Expressions;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit Expressions(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL Expressions<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL Expressions<ReadOnly>;

}  // namespace dna3
