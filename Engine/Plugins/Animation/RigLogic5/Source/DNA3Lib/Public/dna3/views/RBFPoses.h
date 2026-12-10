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

// Per-unit-id identity table of RBF poses with per-pose scale, input controls,
// and the RBF controls the pose drives with parallel weights.
template<class TAccess>
class RBFPoses {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    RBFPoses(const RBFPoses<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::RBFPose;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<float, TAccess>> scales() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> inputControlIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> outputRBFControlIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<float, TAccess>>> outputControlWeights() const;

private:
    template<class>
    friend class RBFPoses;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER RBFPoses(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL RBFPoses<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL RBFPoses<ReadOnly>;

}  // namespace dna3
