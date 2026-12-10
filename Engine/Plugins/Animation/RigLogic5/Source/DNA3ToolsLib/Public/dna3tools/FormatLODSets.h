// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include <dna3tools/Defs.h>
#include <dna3tools/Format.h>

#include <dna3/Access.h>
#include <dna3/Fragment.h>

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/Macros.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstdint>
#include <type_traits>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace dna3tools {

// The format-LOD-set unit's columns over a fragment. Entry i is the LODs a format lists the object
// `objectIds()[i]` at, ascending, where that is not the set its placement's
// chunk states, one entry per (object, format), the entries in ascending format
// order. The importing passes read and rewrite it as well as the
// exporters. The object owns its entries: a removal under an attached
// extension erases them with it. The columns are the whole answer: an object
// with no entry is listed at the set its placement's chunk states, and no function
// here derives that as formatOrder derives an unrecorded index list.
template<class TAccess>
class FormatLODSets {
public:
    using Fragment =
        typename std::conditional<std::is_same<TAccess, dna3::ReadWrite>::value, dna3::Fragment, const dna3::Fragment>::type;
    using Image = typename std::
        conditional<std::is_same<TAccess, dna3::ReadWrite>::value, n2io::ResidentImage, const n2io::ResidentImage>::type;

    // A null fragment is a defect: an assert guard, no Release branch.
    DNA3TOOLS_API_TEMPLATE_MEMBER explicit FormatLODSets(Fragment* fragment);

    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<dna3::AccessAs<n2io::PersistentId, TAccess>> objectIds() const;
    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<dna3::AccessAs<Format, TAccess>> formatTags() const;
    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<dna3::AccessAs<n2io::UnitId, TAccess>>> lodSets() const;

private:
    Image* image_;
};

extern template class DNA3TOOLS_API_TEMPLATE_DECL FormatLODSets<dna3::ReadWrite>;
extern template class DNA3TOOLS_API_TEMPLATE_DECL FormatLODSets<dna3::ReadOnly>;

}  // namespace dna3tools
