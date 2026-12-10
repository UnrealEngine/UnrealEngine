// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include <dna3tools/Defs.h>
#include <dna3tools/Format.h>

#include <dna3/Access.h>
#include <dna3/Fragment.h>

#include <dna3algo/Objects.h>

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/Macros.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

#include <pma/MemoryResource.h>

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstdint>
#include <type_traits>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace dna3tools {

// The format-order unit's columns over a fragment, read and authored as the
// dna3 views read and author theirs: a ReadWrite view's handles create the
// unit and grow its columns through the attached FormatExtension's
// dispatcher, are unbound with none attached while the unit is absent (a
// write through an unbound handle is a guard trip, so an author tests the
// handle first), bind over an existing unit attached or not (in-place
// scalar writes go through, growth is the guard trip) and read empty over
// a non-Mutable backing; a ReadOnly view's never create and read any
// backing.
//
// Entry i (`formatTags()[i]`, `objectTypes()[i]`, `orders()[i]`) is one
// format's list - a dna3 ObjectType's enumeration, or one of the lists of
// dna3tools::objects where a format states one dna3 object type under
// several lists of its own - one entry per (format, list), the entries
// ascending by format and each format's by list, so the bytes do not
// depend on which format imported first: the ids in that format's
// order, where a null id holds a slot the format enumerates with no dna3
// object behind it (an ML control fused into a TransformScatter output),
// so the slots after it keep their index. An INDEX list - a format's
// numbering of the objects of one type - has an entry only where it is not
// the type's defined objects in PersistentId ordinal order; formatOrder
// answers either. Every other list is recorded as stated, and a
// recorded-empty entry means the format states none. `slotNames()`, absent
// or parallel to the entries, holds per entry a list empty or parallel to
// `orders()[i]` whose cells hold the string the format spells for a slot
// beside the object's own name - a null slot's stand-in, a PSDNet slot's
// net name; every other cell stays empty.
template<class TAccess>
class FormatOrders {
public:
    using Fragment =
        typename std::conditional<std::is_same<TAccess, dna3::ReadWrite>::value, dna3::Fragment, const dna3::Fragment>::type;
    using Image = typename std::
        conditional<std::is_same<TAccess, dna3::ReadWrite>::value, n2io::ResidentImage, const n2io::ResidentImage>::type;

    // A null fragment is a defect: an assert guard, no Release branch.
    DNA3TOOLS_API_TEMPLATE_MEMBER explicit FormatOrders(Fragment* fragment);

    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<dna3::AccessAs<Format, TAccess>> formatTags() const;
    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<dna3::AccessAs<n2io::ObjectType, TAccess>> objectTypes() const;
    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<dna3::AccessAs<n2io::PersistentId, TAccess>>> orders() const;
    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<n2io::Buffer<dna3::AccessAs<char, TAccess>>>> slotNames() const;

private:
    Image* image_;
};

extern template class DNA3TOOLS_API_TEMPLATE_DECL FormatOrders<dna3::ReadWrite>;
extern template class DNA3TOOLS_API_TEMPLATE_DECL FormatOrders<dna3::ReadOnly>;

// `format`'s enumeration of `list`, slot by slot: the ids of the recorded
// entry, else, with none, every defined object of `list` in PersistentId
// ordinal order - what an index list with no entry stands for, so a
// removal renumbers the objects behind it there and leaves a null slot in
// a recorded list; a dna3 object type that is no index list of `format`
// is visited the same way with no entry, and a list of dna3tools::objects,
// which no table defines, then has no slot to visit. An
// index list numbers the objects the fragment holds: a slot of its entry
// naming an object the fragment does not hold - one a LOD-filtered load
// left out - is not visited, so the list reads alike whether or not it is
// recorded. A null id is a slot with no object, visited with an `at` whose
// slot is n2io::kInvalidSlot, as an id of any other list that no table of
// `list` defines is. False when `enumerator` is null or stopped the walk,
// and, visiting nothing, where the conversion's units the fragment holds
// fail the gate the converters run over a caller's fragment. It reads no
// LOD, so a fragment stating LOD sets is walked as any other.
// `memRes` holds the walk's scratch (nullptr = default resource).
DNA3TOOLS_API bool formatOrder(const dna3::Fragment& fragment,
                               Format format,
                               n2io::ObjectType list,
                               dna3algo::ObjectEnumerator* enumerator,
                               pma::MemoryResource* memRes = nullptr);

}  // namespace dna3tools
