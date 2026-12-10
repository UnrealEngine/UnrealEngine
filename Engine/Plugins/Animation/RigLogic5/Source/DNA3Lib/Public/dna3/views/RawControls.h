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

// Per-unit-id identity table of Raw controls with per-control clamp range
// and flags. Control flavour (Raw / PSD / ML / RBF / Extension / GUI) is
// encoded in `PersistentId::objectType()` (Types.h).
template<class TAccess>
class RawControls {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    RawControls(const RawControls<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::RawControl;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    // Authored bounds of each control's domain.
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<float, TAccess>> minValues() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<float, TAccess>> maxValues() const;

    // dna3::objectFlags bitmask; Exported = exposed via the GUI / external
    // API.
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<std::uint32_t, TAccess>> flags() const;

private:
    template<class>
    friend class RawControls;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER RawControls(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL RawControls<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL RawControls<ReadOnly>;

}  // namespace dna3
