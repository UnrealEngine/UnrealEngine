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

// Singleton identity table of the compositions; every column is parallel
// to `ids()`, and within a slot `attachmentChildPartIds` is parallel to
// `attachmentParentPartIds`, `providerPartIds` and `correspondenceModes` to
// `followerPartIds`, and `memberLods` to `memberAssetIds`.
template<class TAccess>
class Compositions {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    Compositions(const Compositions<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::Composition;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> attachmentParentPartIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> attachmentChildPartIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> followerPartIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>>> providerPartIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<CorrespondenceMode, TAccess>>> correspondenceModes() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<n2io::AssetId, TAccess>>> memberAssetIds() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<n2io::Buffer<AccessAs<std::uint32_t, TAccess>>>> memberLods() const;

private:
    template<class>
    friend class Compositions;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit Compositions(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL Compositions<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL Compositions<ReadOnly>;

}  // namespace dna3
