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

// Per-unit-id identity table of GUI controls plus the per-control clamp range
// (minValues / maxValues - the slider's domain, distinct from a mapping's
// `fromValue`/`toValue` band).
//
// DELIBERATE asymmetry: no flags() column. GUI controls are pure input
// surface with no per-object flag semantics, and the wire unit carries no
// such column.
template<class TAccess>
class GUIControls {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    GUIControls(const GUIControls<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::GUIControl;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<float, TAccess>> minValues() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<float, TAccess>> maxValues() const;

private:
    template<class>
    friend class GUIControls;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER GUIControls(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL GUIControls<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL GUIControls<ReadOnly>;

}  // namespace dna3
