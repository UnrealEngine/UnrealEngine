// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/views/SkinTransferProxy.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>

#include <cstdint>

namespace dna3 {

struct SkinTransfer;

// Per-unit-id view of `SkinTransferUnit`: entries routing skinning from a
// source mesh through target topology onto the deformed mesh.
template<class TAccess>
class SkinTransfers {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    SkinTransfers(const SkinTransfers<TOther>& other) :
        image_{other.image_},
        unitId_{other.unitId_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Proxy<AccessAs<SkinTransfer, TAccess>>> transfers() const;

private:
    template<class>
    friend class SkinTransfers;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER SkinTransfers(n2io::ResidentImage* image, std::uint32_t unitId);

    n2io::ResidentImage* image_;
    std::uint32_t unitId_;
};

extern template class DNA3API_TEMPLATE_DECL SkinTransfers<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL SkinTransfers<ReadOnly>;

}  // namespace dna3
