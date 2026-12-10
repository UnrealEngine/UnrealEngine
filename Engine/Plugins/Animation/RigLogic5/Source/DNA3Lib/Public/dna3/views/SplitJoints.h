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

#include <tdm/Types.h>
#include <tdm/Vec.h>

#include <cstdint>

namespace dna3 {

// Singleton (unit id 0) identity table of split joints, each one
// contribution of a Split function to the joints of the one part listing
// it (PartMembers, object type SplitJoint) - that part's Joint members,
// its descendants' included - addressed by PID so several functions can
// share one.
//
//   multipliers[ord]        - scales the source value.
//   rotations[ord]          - the rotation record, applied after the
//                             neutral in the own frame of each joint the
//                             split joint drives. Under Euler attributes
//                             the joint's rotation is neutral *
//                             E(multiplier * source value + record), here
//                             the source value being the joint's rotation
//                             delta, as Euler angles, in the source phase
//                             of the Split naming the split joint, and E
//                             the rotation of an angle triple. Under
//                             quaternion attributes the record stands
//                             right of the neutral; how it combines with
//                             the scaled source value is not stated.
//   rotationAttributes[ord] - names each component of the record:
//                             quaternion XYZW, or Euler angles in the
//                             Descriptor's rotation conventions with the
//                             fourth slot unused.
template<class TAccess>
class SplitJoints {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    SplitJoints(const SplitJoints<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::SplitJoint;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<float, TAccess>> multipliers() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<tdm::fvec4, TAccess>> rotations() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<JointAttribute4, TAccess>> rotationAttributes() const;

private:
    template<class>
    friend class SplitJoints;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit SplitJoints(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL SplitJoints<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL SplitJoints<ReadOnly>;

}  // namespace dna3
