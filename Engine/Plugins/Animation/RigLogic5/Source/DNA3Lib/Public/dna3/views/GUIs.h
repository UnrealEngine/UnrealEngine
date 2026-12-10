// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/types/Objects.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/PersistentId.h>

namespace dna3 {

// Singleton (unit id 0) identity table of GUI mapping CONFIGURATIONS -
// each slot is one complete configuration (a "GUI" object) whose entries
// are those naming it in the per-unit-id GUIToRawMapping units. DNA has at
// most one configuration, unnamed, at slot 0.
template<class TAccess>
class GUIs {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    GUIs(const GUIs<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::GUI;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

private:
    template<class>
    friend class GUIs;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit GUIs(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL GUIs<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL GUIs<ReadOnly>;

}  // namespace dna3
