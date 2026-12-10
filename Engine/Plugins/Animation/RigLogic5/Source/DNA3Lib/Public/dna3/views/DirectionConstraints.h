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

#include <tdm/Vec.h>

#include <cstdint>

namespace dna3 {

// Per-unit-id identity table of direction constraints.
template<class TAccess>
class DirectionConstraints {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    DirectionConstraints(const DirectionConstraints<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::DirectionConstraint;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> constrainedJointIds() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<dna3::JointAttribute, TAccess>>> attributes() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> targetJointIds() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<float, TAccess>>> targetWeights() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> targetWeightControlIds() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<tdm::fvec3, TAccess>> aimVectors() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<tdm::fvec3, TAccess>> upVectors() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<dna3::WorldUpMode, TAccess>> worldUpModes() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> upObjectJointIds() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<tdm::fvec3, TAccess>> worldUpVectors() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<dna3::TransformOffset, TAccess>> offsets() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<dna3::OffsetSource, TAccess>> offsetSources() const;

private:
    template<class>
    friend class DirectionConstraints;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER DirectionConstraints(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL DirectionConstraints<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL DirectionConstraints<ReadOnly>;

}  // namespace dna3
