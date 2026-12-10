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

// Singleton (unit id 0) identity table of every expression's phases, owned
// and ordered through `Expressions::expressionPhaseIds`. Every reference to an
// expression's VALUE (function inputs, PSD definition roles) names a
// phase.
//
//   names[ord]             - exported (rig-facing) name.
//   flags[ord]             - dna3::objectFlags bitmask.
//   drivingControlIds[ord] - the control propagating value into the phase;
//                            invalid when the value comes purely from the
//                            function.
//   functionTypes[ord]     - how the phase computes its value from other
//                            phases; the kind populates the operand lists
//                            below and leaves the others empty.
//   inputPhaseIds[ord]     - Combine: the summed phases; Split: the source.
//   multipliers[ord]       - Combine: parallel to inputPhaseIds.
//   splitJointIds[ord]     - Split: the split joints.
//   splitMapIds[ord]       - Split: the split maps.
template<class TAccess>
class ExpressionPhases {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    ExpressionPhases(const ExpressionPhases<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::ExpressionPhase;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<std::uint32_t, TAccess>> flags() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> drivingControlIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<ExpressionFunctionType, TAccess>> functionTypes() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> inputPhaseIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<float, TAccess>>> multipliers() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> splitJointIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> splitMapIds() const;

private:
    template<class>
    friend class ExpressionPhases;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit ExpressionPhases(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL ExpressionPhases<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL ExpressionPhases<ReadOnly>;

}  // namespace dna3
