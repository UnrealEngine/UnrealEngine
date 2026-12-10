// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3 {

// Linear-band contribution from one control (any driving flavour: Raw, PSD,
// ML, RBF, Extension) to one animated map: while input is in [fromValue,
// toValue] the mapping adds slope * input + cut to the output (contributions
// to one output sum; the consumer clamps). Same shape as `GUIToRawMapping`;
// the band is distinct from the per-control clamp range (`RawControls`
// minValues/maxValues).
struct AnimatedMapMapping {
    n2io::PersistentId controlId;
    n2io::PersistentId animatedMapId;
    float fromValue;
    float toValue;
    float slope;
    float cut;
};

// Per-unit-id view of the AnimatedMapMapping unit.
template<class TAccess>
class AnimatedMapMappings {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    AnimatedMapMappings(const AnimatedMapMappings<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<AnimatedMapMapping, TAccess>> mappings() const;

private:
    template<class>
    friend class AnimatedMapMappings;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER AnimatedMapMappings(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL AnimatedMapMappings<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL AnimatedMapMappings<ReadOnly>;

}  // namespace dna3
