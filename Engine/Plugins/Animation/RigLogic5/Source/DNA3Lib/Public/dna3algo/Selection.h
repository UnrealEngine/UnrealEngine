// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// The type-agnostic set of object PersistentIds that flows between pipeline
// passes, plus an optional component selection. An EMPTY selection never
// means
// "everything": a consumer refuses it or no-ops, per its OnEmpty.

#include "dna3algo/Defs.h"
#include "dna3algo/Types.h"

#include <dna3/Types.h>
#include <dna3/types/Aliases.h>

#include <n2io/Buffer.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

#include <arrayview/ArrayView.h>

#include <cstdint>

namespace dna3 {

class Fragment;

}  // namespace dna3

namespace dna3algo {

// The transform COMPONENTS of a joint's driven rows - translation,
// rotation (the Euler and the quaternion family alike), scale - as a mask.
// It addresses every store keyed by (joint, attribute): a delta group's rows
// (jointIds / attributes / deltas), an RBF solver's driver rows, a transform
// scatter op's outputs (outputJointIds / outputAttributes / sourceIndices).
// A store without an attribute axis - a mesh, a control, the hierarchy, a
// joint's identity and neutral records, its auxiliary rows - is not
// addressed: a component selection never deletes the object. A tag outside
// TranslationX .. ScaleZ (Invalid, unknown) is of no component, so no
// component selection covers it; kWholeObject is no component selection -
// the whole object, every row.
using AttributeComponents = std::uint32_t;

namespace attributes {
constexpr AttributeComponents kWholeObject = 0u;
constexpr AttributeComponents kTranslation = 1u << 0;
constexpr AttributeComponents kRotation = 1u << 1;
constexpr AttributeComponents kScale = 1u << 2;
constexpr AttributeComponents kEveryComponent = kTranslation | kRotation | kScale;

// The component bit of a row tag; 0 for a tag of no component.
constexpr AttributeComponents componentOf(dna3::JointAttribute attribute) {
    return attribute >= dna3::JointAttribute::ScaleX         ? (attribute <= dna3::JointAttribute::ScaleZ ? kScale : 0u)
           : attribute >= dna3::JointAttribute::EulerX       ? kRotation
           : attribute >= dna3::JointAttribute::TranslationX ? kTranslation
                                                             : 0u;
}

// Whether `components` covers a row tagged `attribute`.
constexpr bool covers(AttributeComponents components, dna3::JointAttribute attribute) {
    return components == kWholeObject || (components & componentOf(attribute)) != 0u;
}
}  // namespace attributes

// One row index per visit. Return false to stop the walk.
class DNA3ALGO_API_TYPE IndexEnumerator {
public:
    DNA3ALGO_API_MEMBER virtual ~IndexEnumerator();

    virtual bool visit(n2io::LengthType index) = 0;
};

// Hands `enumerator` the indices, ascending, of the rows of one store whose
// tag `components` covers; `attributes` is the store's own tag column
// (group.attributes(), solvers.attributes()[s], scatters.outputAttributes()
// [o]), so the row indices address its jointIds and matrix rows directly.
// `data` counts the rows delivered. A Debug build asserts after each visit
// that `attributes` still reads its length.
DNA3ALGO_API Result componentRows(n2io::Buffer<const dna3::JointAttribute> attributes,
                                  AttributeComponents components,
                                  IndexEnumerator* enumerator);

// One id per visit. Return false to stop the walk.
class DNA3ALGO_API_TYPE IdEnumerator {
public:
    DNA3ALGO_API_MEMBER virtual ~IdEnumerator();

    virtual bool visit(n2io::PersistentId id) = 0;
};

// A moved-from Selection may only be destroyed, assigned to, or copied
// from: copying it yields an empty selection, assigning to it revives it.
class DNA3ALGO_API_TYPE Selection {
public:
    DNA3ALGO_API_MEMBER explicit Selection(dna3::MemoryResource* memRes = nullptr);
    DNA3ALGO_API_MEMBER Selection(const Selection& other);
    DNA3ALGO_API_MEMBER Selection(Selection&& other) noexcept;
    DNA3ALGO_API_MEMBER Selection& operator=(const Selection& other);
    DNA3ALGO_API_MEMBER Selection& operator=(Selection&& other) noexcept;
    DNA3ALGO_API_MEMBER ~Selection();

    DNA3ALGO_API_MEMBER void insert(n2io::PersistentId id);
    DNA3ALGO_API_MEMBER void erase(n2io::PersistentId id);
    DNA3ALGO_API_MEMBER bool contains(n2io::PersistentId id) const;
    DNA3ALGO_API_MEMBER n2io::SizeType size() const;
    DNA3ALGO_API_MEMBER bool empty() const;
    DNA3ALGO_API_MEMBER void clear();

    // The ids the chain explicitly excluded from the consumer's reach -
    // named by Select::excluding, or the base of an invert step; nothing
    // else excludes - beside the members; a consumer checks its cascade
    // against them. A later step outranks an earlier one (the call order
    // rules): insert() clears the mark and exclude() removes the member, so
    // the excluded ids are always disjoint from the members; clear()
    // empties both and drops the components - a consumer leaves nothing
    // for the next Select.
    DNA3ALGO_API_MEMBER void exclude(n2io::PersistentId id);
    DNA3ALGO_API_MEMBER bool excluded(n2io::PersistentId id) const;
    DNA3ALGO_API_MEMBER n2io::SizeType excludedSize() const;

    // Hands `enumerator` every member, each once; `data` counts the ids
    // delivered. The order is the hashed set's: unspecified - neither
    // insertion's nor the ids' - and the same on every walk of a selection
    // not edited in between. Editing the selection from a visit - moving
    // it away and destroying it included - is a defect.
    DNA3ALGO_API_MEMBER Result ids(IdEnumerator* enumerator) const;
    // The same over the excluded ids.
    DNA3ALGO_API_MEMBER Result excluded(IdEnumerator* enumerator) const;

    // Replace the members with `universe` minus the current members; the
    // former members within `universe` become excluded (the base) and the
    // new members lose their mark.
    DNA3ALGO_API_MEMBER void invertWithin(av::ConstArrayView<n2io::PersistentId> universe);

    DNA3ALGO_API_MEMBER void setComponents(AttributeComponents mask);
    DNA3ALGO_API_MEMBER AttributeComponents components() const;

    // The resource the selection allocates on: the one given, null where
    // none was - the default one.
    DNA3ALGO_API_MEMBER dna3::MemoryResource* memoryResource() const;

private:
    friend struct SelectionAccess;

    struct Impl;
    dna3::ScopedPtr<Impl, dna3::PolyAllocatorDestroy<Impl>> pImpl;
};

}  // namespace dna3algo
