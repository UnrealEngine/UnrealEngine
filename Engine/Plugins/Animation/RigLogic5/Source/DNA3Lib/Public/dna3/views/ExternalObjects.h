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

// Singleton identity table of the external objects; every column is
// parallel to `ids()`.
template<class TAccess>
class ExternalObjects {
public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    ExternalObjects(const ExternalObjects<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<n2io::PersistentId, TAccess>> ids() const;

    DNA3API_TEMPLATE_MEMBER static constexpr n2io::ObjectType objectType() {
        return objects::ExternalObject;
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> names() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> types() const;

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> keys() const;

private:
    template<class>
    friend class ExternalObjects;
    friend class Fragment;

    DNA3API_TEMPLATE_MEMBER explicit ExternalObjects(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL ExternalObjects<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL ExternalObjects<ReadOnly>;

}  // namespace dna3
