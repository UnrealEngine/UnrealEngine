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

// Per-unit-id identity table of PSD controls, one slot per PSD control.
// `names()` may be empty - the DNA wire format has no per-PSD label;
// `inputControlIds()[s]` and `multipliers()[s]` are slot s's net.
template<class TAccess>
class PSDControls {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    PSDControls(const PSDControls<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::PSDControl;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> inputControlIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<float, TAccess>>> multipliers() const;

private:
    template<class>
    friend class PSDControls;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER PSDControls(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL PSDControls<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL PSDControls<ReadOnly>;

}  // namespace dna3
