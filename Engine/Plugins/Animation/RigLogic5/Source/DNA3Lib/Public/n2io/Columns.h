// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// The declaration language of a described owner (unit or record). Each
// field descriptor in Reflect<Owner>::Fields may carry, beside its access
// surface:
//
//   using Column    = KeyColumn<F> | DataColumn<F, disposition...> |
//                     RefColumn<F, disposition...>;
//                     - engine classification and LOCAL structural
//                       membership; the only declaration an edit reads.
//   using Reference = ReferenceSpec<tags...>;   (RefColumn descriptors)
//                     - what the stored ids MEAN: Target<T>, one role
//                       (OwnerRef / OwnedList / ParentRef / Pairing),
//                       SelfEdgeIsRoot, CoActive, AllowUnresolved.
//   using Metadata  = MetadataList<annotations...>;
//                     - consumer annotations (DisplayName, NamePolicy,
//                       CorrespondsTo, IndicesInto); never membership.
//
// and an owner may declare, on its Reflect specialization,
//
//   using Bindings  = BindingList<Binding<F, G, ...>, ...>;
//                     - reference fields whose cells at one entry are set
//                       or null together; no engine table.
//
// ColumnsOf<Owner> DERIVES every engine table from that one enumeration in
// declaration order: the key-parallel group, the anchor groups (a keyless
// owner's members; a keyed entry's inner lists), the reference columns,
// the display-name column.
// Every guard below refuses at the declaration; nothing is repaired
// downstream.

#include "n2io/Macros.h"
#include "n2io/TypeDefs.h"
#include "n2io/TypeList.h"
#include "n2io/Types.h"
#include "n2io/Utils.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// Descriptor base: the access surface of one member. A descriptor still
// spells its name() and, when it carries a Column, its kOffset. Without a
// Column it is a plain field: every structural walk descends it like any
// member (a record array's rows included); it joins no table. A flat
// column of scalars may state `static constexpr <element> defaultEntry()`:
// what each entry holds where the column is absent - a unit stored at a
// declaration that predates it, as the schema's consumer reads it - and
// what a conversion that adds the column writes. Not stated: the zero
// entry. An entry an edit inserts is zero either way.
template<class TOwner, class TValue, TValue TOwner::* kMember>
struct Field {
    using Owner = TOwner;
    using Value = TValue;

    static Value& of(Owner& owner) {
        return owner.*kMember;
    }

    static const Value& of(const Owner& owner) {
        return owner.*kMember;
    }
};

// Whether a descriptor states a defaultEntry(); public beside the Field it
// reads: a schema's consumer answers an absent column through it.
template<class TField>
class HasDefaultEntry {
private:
    template<class U>
    static auto detect(int) -> decltype(static_cast<void>(U::defaultEntry()), std::true_type());

    template<class>
    static std::false_type detect(...);

public:
    static const bool value = decltype(detect<TField>(0))::value;
};

namespace impl {

// A list of scalars: its entries move byte-wise.
template<class T>
struct IsScalarList : std::false_type {};
template<class U>
struct IsScalarList<Array<U>> : std::integral_constant<bool, std::is_arithmetic<U>::value || std::is_enum<U>::value> {};

}  // namespace impl

// The element type of a column stating a defaultEntry().
template<class TField>
struct DefaultEntryOf {
    using type = decltype(TField::defaultEntry());

    static_assert(impl::IsScalarList<typename TField::Value>::value && std::is_same<typename TField::Value, Array<type>>::value,
                  "a defaultEntry() answers the element of its own flat column of scalars: a list, a record, a column "
                  "of lists or a scalar member states none");
};

namespace impl {

template<std::size_t V, std::size_t... Vs>
struct ValueOccurrences;

template<std::size_t V>
struct ValueOccurrences<V> {
    static const std::size_t value = 0;
};

template<std::size_t V, std::size_t Head, std::size_t... Tail>
struct ValueOccurrences<V, Head, Tail...> {
    static const std::size_t value = (Head == V ? 1u : 0u) + ValueOccurrences<V, Tail...>::value;
};

template<std::size_t... Vs>
struct ValuesUnique;

template<>
struct ValuesUnique<> {
    static const bool value = true;
};

template<std::size_t Head, std::size_t... Tail>
struct ValuesUnique<Head, Tail...> {
    static const bool value = ValueOccurrences<Head, Tail...>::value == 0 && ValuesUnique<Tail...>::value;
};

template<bool... Bs>
struct CountOf;

template<>
struct CountOf<> {
    static const std::size_t value = 0;
};

template<bool Head, bool... Tail>
struct CountOf<Head, Tail...> {
    static const std::size_t value = (Head ? 1u : 0u) + CountOf<Tail...>::value;
};

}  // namespace impl

template<class TUnit, std::size_t KeyOffset, std::size_t... ColumnOffsets>
struct ParallelColumns {
    using Unit = TUnit;

    static_assert(impl::ValuesUnique<ColumnOffsets...>::value,
                  "a member is declared by at most one column - a duplicate would be edited once per occurrence");

    static const std::size_t kKeyOffset = KeyOffset;
    static const std::size_t kLength = sizeof...(ColumnOffsets);

    // Declaration order; the trailing sentinel keeps the array non-empty for
    // an empty pack, readers stop at kLength.
    static const std::size_t* columnOffsets() {
        static const std::size_t offsets[] = {ColumnOffsets..., 0};
        return offsets;
    }

    static bool declaresColumn(std::size_t memberOffset) {
        const std::size_t* offsets = columnOffsets();
        for (std::size_t i = 0; i < kLength; ++i) {
            if (offsets[i] == memberOffset) {
                return true;
            }
        }
        return false;
    }
};

template<class TUnit, std::size_t KeyOffset, std::size_t... ColumnOffsets>
const std::size_t ParallelColumns<TUnit, KeyOffset, ColumnOffsets...>::kKeyOffset;

template<class TUnit, std::size_t KeyOffset, std::size_t... ColumnOffsets>
const std::size_t ParallelColumns<TUnit, KeyOffset, ColumnOffsets...>::kLength;

template<class TUnit>
struct ParallelColumnsOf;

// Flag bits describing one reference column, derived from its ReferenceSpec
// - the runtime transport. The flags are declarations about the stored data,
// TRANSPORTED by the engine and interpreted by the engine's attribution and
// topology and by the schema's consumers. OwnerRef, OwnedList, Pairing and
// ParentRef are ROLES - each gives the column's edge a different graph
// meaning, so a column carries at most one. Roles, the SelfEdgeIsRoot
// topology and the CoActive / AllowUnresolved policies all travel as these
// flags - there is no separate role enumeration; ReferenceSpec guarantees
// their exclusivity at declaration.
enum class RefFlags : std::uint32_t {
    None = 0,
    // The target must be CO-ACTIVE with the referrer: present at every
    // unit id where the referrer is present. Most references deliberately
    // do NOT carry this:
    // containers may list objects beyond their own activity and consumers
    // intersect at evaluation.
    CoActive = 1 << 0,
    // May legitimately hold unresolved ids (authoring placeholders):
    // dangling is not an error here, and editing passes must not null it.
    AllowUnresolved = 1 << 1,
    // The column IS the owning identity of its record, not an edge: it
    // attributes the record's other references (nested records included)
    // to an owner, and is itself validated like a plain reference. On a
    // member of an anchor group the record is the group's ENTRY (a keyless
    // unit's row, a record's row, a keyed entry's inner-list row): the entry
    // exists for the object it names, and editing passes erase it with that
    // object - its whole group, matrix row or column included - never null
    // it. Which of the two a column's cells own is its OwnershipScope. A
    // dependent (ParallelTo), a matrix or a pool carries no OwnerRef.
    // Attribution of the group's OTHER reference cells follows the owner
    // only on a keyless owner; beside a key they attribute to the keyed
    // row (its id is the scope's).
    OwnerRef = 1 << 2,
    // A self-reference marks a root, not a dependency edge.
    SelfEdgeIsRoot = 1 << 3,
    // The column LISTS the records this record owns, in sequence order: the
    // inverse of OwnerRef, held on the owning side. Editing passes remove the
    // listed records with their owner and erase (never null) a removed
    // record's entry, so the sequence keeps no hole.
    OwnedList = 1 << 4,
    // The column names a PEER in a symmetric relation (a mirror): no
    // dependency either way, so the reference graph carries no edge for it;
    // validation and detachment judge and null it like any reference.
    Pairing = 1 << 5,
    // The column names the record's PARENT in a hierarchy of its own type:
    // the child is the parent's dependent and the parent carries its subtree
    // (a kept parent keeps its children live). Unlike OwnerRef the child
    // keeps its identity when the parent goes - its cell nulls and it
    // re-roots.
    ParentRef = 1 << 6,
    // The cell's ENTRY exists for the object it names - a mapping or
    // attribution entry, not a payload reference: the record holding a
    // scalar cell, the anchor-group entry or list element holding an array
    // cell. Editing passes erase the entry with that object (its whole
    // group along) and never null the cell, which would leave an entry
    // without its meaning. A policy, not a role: it attributes nothing, a
    // record may carry several, and the roles that already erase their
    // entry (OwnerRef on an entry, OwnedList) do not carry it. Beside a key
    // it sits on an entry's inner lists only - a keyed entry is removed
    // through its key, never erased through a reference - and never on a
    // Pool. The last bit of the byte: a ninth flag widens the underlying
    // type.
    ErasedWithTarget = 1 << 7,
};

constexpr RefFlags operator|(RefFlags a, RefFlags b) {
    return static_cast<RefFlags>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

constexpr bool anyOf(RefFlags flags, RefFlags query) {
    return (static_cast<std::uint32_t>(flags) & static_cast<std::uint32_t>(query)) != 0u;
}

// What an OwnerRef cell owns - declared, carried by every introspection
// record of the column, never inferred from a disposition: Record, the keyed
// or scalar record whose own owner the cell names (a key-parallel or scalar
// OwnerRef column); Entry, the identity-less entry of an anchor group (an
// OwnerRef Anchor column); None, the cell is no OwnerRef.
enum class OwnershipScope : std::uint8_t {
    None,
    Record,
    Entry,
};

// Dispositions - a column type's trailing pack, at most one, Array-valued
// columns only (a scalar column inherits its entry's context):
//   (none)              - keyed owner: element-for-element with the key.
//   ParallelTo<TAnchor [, Required]>
//                       - element-for-element with TAnchor, an Anchor column
//                         of the SAME owner, or ABSENT: length 0 beside a
//                         populated anchor (an auxiliary unit may omit a
//                         column) - Propagation::On cascades skip it and the
//                         UnitLayout gate admits it; a keyed table's
//                         key-parallel columns admit no absence.
//   Anchor              - this column heads an independent local group its
//                         siblings pair to.
//   Matrix<TRows, TColumns [, Required]>
//                       - a row-major [rows x columns] matrix in one flat
//                         list of scalar cells: rows follow the Anchor column
//                         TRows, columns the Anchor column TColumns (both of
//                         the SAME owner, distinct). A member of BOTH groups:
//                         a rows-anchor edit edits whole rows, a columns-
//                         anchor edit every row's cell at that column -
//                         insert, remove, resize, move and copy alike; a
//                         cross-unit move or copy needs the other axis to
//                         agree on both sides (a row carries width cells, a
//                         column rows cells). ABSENT (length 0) beside
//                         populated anchors is optional data that
//                         materializes at rows x columns alone; beside an
//                         EMPTY columns anchor a matrix holds rows x 0 = 0
//                         cells - a populated one fails the UnitLayout gate,
//                         and no Propagation::On edit creates it. An edit
//                         TARGETING the matrix under Propagation::On
//                         refuses, bar the resize to its own length and
//                         that materialization: the axis would be
//                         ambiguous.
//   Pool                - storage shared across entries: the length is data
//                         volume, not entry count (the flat pool of a
//                         compressed-sparse layout). Entry edits must NOT
//                         propagate into it; reclaiming a removed entry's
//                         span is a consumer-tier pass.
// Beside a key, Anchor / ParallelTo / Matrix sit on an Array<Array<U>>
// column and speak of the ENTRY's inner lists: the outer array follows the
// key as every Array column does, the inner list at each entry heads or
// follows that entry's group. On a keyless owner or a record they speak of
// the direct members.
struct Anchor {};

struct Pool {};

// A ParallelTo or Matrix column's trailing tag: absence beside a populated
// anchor is malformed, a validator's finding; without the tag absence is
// optional data. Of the engine only a binding's conformance reads it, at
// compile time: a ParallelTo column joins a binding only with it, its cells
// then following its anchor's entries. The introspection records
// report it as `required`, true for a key-parallel column too (the gate
// holds it to the key). As a UnitDef's trailing tag it is of the unit type
// (UnitDef::kRequired).
struct Required {};

template<class TAnchorField, class... TRequired>
struct ParallelTo {};

template<class TRowsField, class TColumnsField, class... TRequired>
struct Matrix {};

// Reference tags.
struct CoActive {};
struct AllowUnresolved {};
struct OwnerRef {};
struct SelfEdgeIsRoot {};
struct OwnedList {};
struct Pairing {};
struct ParentRef {};
struct ErasedWithTarget {};

// Every stored id names an object of the ONE keyed table TUnit, so a
// resolved-but-wrong-type id can be reported. Declare only where the domain is
// truly single-type: a domain gate must never reject well-formed input.
template<class TUnit>
struct Target {
    using Unit = TUnit;
};

// Annotations.

// The table's human-facing label column; implies no uniqueness.
struct DisplayName {};

// Declared duplicate-name constraint over the DisplayName column; None is
// the undeclared state the introspection records carry, never a spelling.
enum class NameUniqueness : std::uint8_t {
    None,
    PerObjectType,
};

template<NameUniqueness Uniqueness>
struct NamePolicy {
    static_assert(Uniqueness != NameUniqueness::None, "NamePolicy<NameUniqueness::None> declares nothing - omit the policy");
    static const NameUniqueness kUniqueness = Uniqueness;
};

template<NameUniqueness Uniqueness>
const NameUniqueness NamePolicy<Uniqueness>::kUniqueness;

// The stored edge a description correlates through: Forward - MY declared
// RefColumn points at the foreign owner's entry; Reverse - the foreign
// owner's RefColumn points at MY key. No wire data of its own.
struct Forward {};
struct Reverse {};

template<class TDirection, class TRefField>
struct Via {};

// Which values a description selects on each side: WholeField - the
// complete field of the owner instance; EntryValue - the key-parallel
// outer-array element at a table slot.
struct WholeField {};
struct EntryValue {};

// Element i of the selected source sequence corresponds to element i of the
// selected foreign sequence. Description only: it resizes no foreign data,
// resolves no join and remaps no index.
template<class TForeignField, class TVia, class TSourceScope, class TTargetScope>
struct CorrespondsTo {};

// The selected source integers denote elements of the selected foreign
// sequence (every value below its length); says nothing about lengths.
template<class TForeignField, class TVia, class TSourceScope, class TTargetScope>
struct IndicesInto {};

// "No declared referent domain": the *Value form is the compile-time
// transport (tag folds run on the raw uint16), the ObjectType form what the
// runtime records carry.
static const std::uint16_t kNoTargetObjectTypeValue = 0xFFFFu;
static constexpr ObjectType kNoTargetObjectType = ObjectType{kNoTargetObjectTypeValue};

template<class TField>
struct KeyColumn;

template<typename T>
struct Reflect;

namespace impl {

template<class TUnit>
struct HasSingletonUnit;

// Detection works against the Reflect forward declaration alone.
template<typename T>
class HasDescribedFields {
private:
    template<typename U>
    static auto detect(int) -> decltype(static_cast<std::size_t>(Reflect<U>::Fields::kLength), std::true_type());

    template<typename>
    static std::false_type detect(...);

public:
    static const bool value = decltype(detect<T>(0))::value;
};

// Detection against the descriptor's optional aliases.
template<typename TField>
class DeclaresColumn {
private:
    template<typename U>
    static auto detect(int) -> decltype(static_cast<typename U::Column*>(nullptr), std::true_type());

    template<typename>
    static std::false_type detect(...);

public:
    static const bool value = decltype(detect<TField>(0))::value;
};

template<typename TField>
class DeclaresReference {
private:
    template<typename U>
    static auto detect(int) -> decltype(static_cast<typename U::Reference*>(nullptr), std::true_type());

    template<typename>
    static std::false_type detect(...);

public:
    static const bool value = decltype(detect<TField>(0))::value;
};

template<typename TField>
class DeclaresMetadata {
private:
    template<typename U>
    static auto detect(int) -> decltype(static_cast<typename U::Metadata*>(nullptr), std::true_type());

    template<typename>
    static std::false_type detect(...);

public:
    static const bool value = decltype(detect<TField>(0))::value;
};

template<class T>
struct IsKeyColumn : std::false_type {};
template<class TF>
struct IsKeyColumn<KeyColumn<TF>> : std::true_type {};

// The KeyColumn of a described type's Fields, found WITHOUT ColumnsOf: the
// foreign side of a description must not instantiate its own tables from
// this owner's guard (the two may describe each other).
template<class TF, bool Declared = DeclaresColumn<TF>::value>
struct FieldIsKey : std::false_type {};

template<class TF>
struct FieldIsKey<TF, true> : IsKeyColumn<typename TF::Column> {};

template<class TList>
struct KeyColumnIn;

template<class... TFields>
struct KeyColumnIn<TypeList<TFields...>> {
    static const bool kFound = CountOf<FieldIsKey<TFields>::value...>::value != 0;
};

template<class T>
struct IsSlotMapValue {
    static const bool value = false;
};

template<std::uint16_t OTV>
struct IsSlotMapValue<SlotMap<OTV>> {
    static const bool value = true;
};

// Only a SlotMap-valued field is asked for its Column: the lookup runs
// while a self-targeting RefColumn is still being defined, and asking that
// column would close the cycle.
template<class TF, bool SlotMapValued = IsSlotMapValue<typename std::remove_cv<typename TF::Value>::type>::value>
struct FieldIsKeySlotMap : std::false_type {};

template<class TF>
struct FieldIsKeySlotMap<TF, true> : FieldIsKey<TF> {};

// The key picked by one flag per field: type flags matched by pattern and
// a complete no-key primary, never a deduced bool pack - the v140 front
// end deduces neither.
template<class TFields, class TFlags>
struct KeyFieldPick {
    using type = void;
};

template<class F, class... Fs, class... TFlags>
struct KeyFieldPick<TypeList<F, Fs...>, TypeList<std::true_type, TFlags...>> {
    using type = F;
};

template<class F, class... Fs, class... TFlags>
struct KeyFieldPick<TypeList<F, Fs...>, TypeList<std::false_type, TFlags...>>
    : KeyFieldPick<TypeList<Fs...>, TypeList<TFlags...>> {};

template<class TList>
struct KeyFieldIn;

template<class... TFields>
struct KeyFieldIn<TypeList<TFields...>> {
    using type = typename KeyFieldPick<TypeList<TFields...>,
                                       TypeList<std::integral_constant<bool, FieldIsKeySlotMap<TFields>::value>...>>::type;
};

template<class TField>
struct FieldValueOrVoid {
    using type = typename TField::Value;
};

template<>
struct FieldValueOrVoid<void> {
    using type = void;
};

template<class TSlotMap>
struct SlotMapObjectTypeValue {
    static const std::uint16_t value = TSlotMap::objectType().value;
};

template<>
struct SlotMapObjectTypeValue<void> {
    static const std::uint16_t value = kNoTargetObjectTypeValue;
};

// Target<TUnit> derives the referent type from the target's KeyColumn
// field (SlotMap<OTV>::objectType()) - no per-unit type mapping anywhere.
template<class TTag>
struct TagTargetObjectType {
    static const bool kKeyed = true;
    static const std::uint16_t value = kNoTargetObjectTypeValue;
};

template<class TUnit>
struct TagTargetObjectType<Target<TUnit>> {
    typedef typename KeyFieldIn<typename Reflect<TUnit>::Fields::List>::type KeyField;
    static const bool kKeyed = !std::is_same<KeyField, void>::value;
    static const std::uint16_t value = SlotMapObjectTypeValue<typename FieldValueOrVoid<KeyField>::type>::value;
};

template<class... TTags>
struct PackTargetKeyed : std::integral_constant<bool, AllOf<TagTargetObjectType<TTags>::kKeyed...>::value> {};

template<class... TTags>
struct PackTargetObjectType;

template<>
struct PackTargetObjectType<> {
    static const std::uint16_t value = kNoTargetObjectTypeValue;
};

template<class THead, class... TTail>
struct PackTargetObjectType<THead, TTail...> {
    static const std::uint16_t value = TagTargetObjectType<THead>::value != kNoTargetObjectTypeValue
                                           ? TagTargetObjectType<THead>::value
                                           : PackTargetObjectType<TTail...>::value;
};

template<class T>
struct IsTarget : std::false_type {};
template<class TUnit>
struct IsTarget<Target<TUnit>> : std::true_type {};

using ReferenceRoles = TypeList<OwnerRef, OwnedList, Pairing, ParentRef>;
using PlainReferenceTags =
    TypeList<CoActive, AllowUnresolved, OwnerRef, SelfEdgeIsRoot, OwnedList, Pairing, ParentRef, ErasedWithTarget>;

template<class T>
struct IsReferenceTag : std::integral_constant<bool, Contains<T, PlainReferenceTags>::value || IsTarget<T>::value> {};

template<class... TTags>
struct NumPackRoles : CountOf<Contains<TTags, ReferenceRoles>::value...> {};

template<class... TTags>
struct NumPackTargets : CountOf<IsTarget<TTags>::value...> {};

}  // namespace impl

// The meaning of a RefColumn's stored ids. Absent = ordinary reference
// semantics with no extra tags.
template<class... TTags>
struct ReferenceSpec {
    static_assert(impl::AllOf<impl::IsReferenceTag<TTags>::value...>::value,
                  "unknown type in a ReferenceSpec - a reference tag is Target<T>, a role "
                  "(OwnerRef/OwnedList/ParentRef/Pairing), SelfEdgeIsRoot, CoActive, AllowUnresolved or ErasedWithTarget; "
                  "dispositions belong in Column, annotations in Metadata");
    static_assert(impl::NumPackTargets<TTags...>::value <= 1,
                  "a reference names at most one Target - a second referent domain would be silently shadowed");
    static_assert(impl::NumPackRoles<TTags...>::value <= 1,
                  "a reference carries at most one role (OwnerRef/OwnedList/ParentRef/Pairing) - a second would give its "
                  "edge a contradictory graph meaning");
    static_assert(!impl::Contains<ErasedWithTarget, TypeList<TTags...>>::value ||
                      (impl::NumPackRoles<TTags...>::value == 0 && !impl::Contains<AllowUnresolved, TypeList<TTags...>>::value &&
                       !impl::Contains<SelfEdgeIsRoot, TypeList<TTags...>>::value),
                  "ErasedWithTarget is the plain edge's erase policy: a role already decides what goes with what, an "
                  "AllowUnresolved cell is never edited and a self-root is no edge");

    using Tags = TypeList<TTags...>;
    static const bool kTargetKeyed = impl::PackTargetKeyed<TTags...>::value;
    static const RefFlags kFlags = static_cast<RefFlags>(
        (impl::Contains<CoActive, Tags>::value ? static_cast<std::uint32_t>(RefFlags::CoActive) : 0u) |
        (impl::Contains<AllowUnresolved, Tags>::value ? static_cast<std::uint32_t>(RefFlags::AllowUnresolved) : 0u) |
        (impl::Contains<OwnerRef, Tags>::value ? static_cast<std::uint32_t>(RefFlags::OwnerRef) : 0u) |
        (impl::Contains<SelfEdgeIsRoot, Tags>::value ? static_cast<std::uint32_t>(RefFlags::SelfEdgeIsRoot) : 0u) |
        (impl::Contains<OwnedList, Tags>::value ? static_cast<std::uint32_t>(RefFlags::OwnedList) : 0u) |
        (impl::Contains<Pairing, Tags>::value ? static_cast<std::uint32_t>(RefFlags::Pairing) : 0u) |
        (impl::Contains<ParentRef, Tags>::value ? static_cast<std::uint32_t>(RefFlags::ParentRef) : 0u) |
        (impl::Contains<ErasedWithTarget, Tags>::value ? static_cast<std::uint32_t>(RefFlags::ErasedWithTarget) : 0u));
    static const std::uint16_t kTargetObjectTypeValue = impl::PackTargetObjectType<TTags...>::value;
};

template<class... TTags>
const RefFlags ReferenceSpec<TTags...>::kFlags;
template<class... TTags>
const std::uint16_t ReferenceSpec<TTags...>::kTargetObjectTypeValue;

namespace impl {

template<class T>
struct IsParallelTo : std::false_type {};
template<class TA, class... TR>
struct IsParallelTo<ParallelTo<TA, TR...>> : std::true_type {};

template<class T>
struct IsMatrix : std::false_type {};
template<class TR, class TC, class... TQ>
struct IsMatrix<Matrix<TR, TC, TQ...>> : std::true_type {};

template<class T>
struct IsDisposition : std::integral_constant<bool,
                                              std::is_same<T, Anchor>::value || std::is_same<T, Pool>::value ||
                                                  IsParallelTo<T>::value || IsMatrix<T>::value> {};

template<class T>
struct IsArrayValueBare : std::false_type {};
template<class U>
struct IsArrayValueBare<Array<U>> : std::true_type {};

// Classification sees through cv like every shape guard.
template<class T>
struct IsArrayValue : IsArrayValueBare<typename std::remove_cv<T>::type> {};

template<class TField, bool Declared = DeclaresReference<TField>::value>
struct ReferenceSpecOf {
    using type = ReferenceSpec<>;
};

template<class TField>
struct ReferenceSpecOf<TField, true> {
    using type = typename TField::Reference;
};

template<class... TDispositions>
struct ColumnPackConformance {
    static_assert(AllOf<IsDisposition<TDispositions>::value...>::value,
                  "unknown type in a column pack - a disposition is ParallelTo<anchor column>, Matrix<rows anchor, columns "
                  "anchor>, Anchor or Pool; reference tags belong in Reference, annotations in Metadata");
    static_assert(sizeof...(TDispositions) <= 1, "a column declares at most one disposition (ParallelTo/Matrix/Anchor/Pool)");
};

}  // namespace impl

// Column types. Every type exposes the descriptor (Field), its offset
// (kOffset) and its disposition pack (Dispositions) so pack metaprograms
// stay uniform.
template<class TField>
struct KeyColumn {
    using Field = TField;
    static const std::size_t kOffset = TField::kOffset;
    using Dispositions = TypeList<>;
};

template<class TField>
const std::size_t KeyColumn<TField>::kOffset;

template<class TField, class... TDispositions>
struct DataColumn : impl::ColumnPackConformance<TDispositions...> {
    static_assert(impl::IsArrayValue<typename TField::Value>::value || sizeof...(TDispositions) == 0,
                  "a scalar column declares no disposition - it inherits its entry's context");
    using Field = TField;
    static const std::size_t kOffset = TField::kOffset;
    using Dispositions = TypeList<TDispositions...>;
};

template<class TField, class... TDispositions>
const std::size_t DataColumn<TField, TDispositions...>::kOffset;

// The value shapes an OwnerRef column may take - every one is read as an
// owner SOURCE: a record's one owner, a group's per-entry owners, a keyed
// table's per-entry owner lists. Any other shape would conform, advertise
// an ownership scope and own nothing.
template<class T>
struct IsOwnerRefValue
    : std::integral_constant<bool,
                             std::is_same<T, PersistentId>::value || std::is_same<T, Array<PersistentId>>::value ||
                                 std::is_same<T, Array<Array<PersistentId>>>::value> {};

template<class TField, class... TDispositions>
struct RefColumn : impl::ColumnPackConformance<TDispositions...> {
    static_assert(impl::IsArrayValue<typename TField::Value>::value || sizeof...(TDispositions) == 0,
                  "a scalar column declares no disposition - it inherits its entry's context");
    using Field = TField;
    static const std::size_t kOffset = TField::kOffset;
    using Dispositions = TypeList<TDispositions...>;
    using Reference = typename impl::ReferenceSpecOf<TField>::type;
    static const RefFlags kFlags = Reference::kFlags;
    static_assert(!anyOf(kFlags, RefFlags::OwnerRef) ||
                      IsOwnerRefValue<typename std::remove_cv<typename TField::Value>::type>::value,
                  "an OwnerRef column is an owner source: PersistentId (a record's owner), Array<PersistentId> (a group's "
                  "per-entry owners) or Array<Array<PersistentId>> (a keyed table's per-entry owner lists)");
    static const std::uint16_t kTargetObjectTypeValue = Reference::kTargetObjectTypeValue;
    static const bool kTargetKeyed = Reference::kTargetKeyed;
};

template<class TField, class... TDispositions>
const std::size_t RefColumn<TField, TDispositions...>::kOffset;
template<class TField, class... TDispositions>
const RefFlags RefColumn<TField, TDispositions...>::kFlags;
template<class TField, class... TDispositions>
const std::uint16_t RefColumn<TField, TDispositions...>::kTargetObjectTypeValue;

namespace impl {

struct FieldIdentityTag {};

}  // namespace impl

// Identity of one declared field DESCRIPTOR, valid within the module that
// instantiated the walk: distinct descriptors compare unequal even when
// their names collide, so description endpoints need no name registry.
// Compare only ids one module produced (FieldMetadata::fieldId,
// ReferenceMetadata::fieldId, OwnerAnchorMetadata::fieldId,
// KeyTableMetadata::*FieldId, FieldDescription::*FieldId,
// DeclaredBinding::fieldIds) - a template static's address is per-module
// under export-less linkage. Never a wire id. A typed pointer: an id is a
// constant expression, which an object address converted to void* is not
// under every supported compiler.
typedef const impl::FieldIdentityTag* FieldId;

namespace impl {

template<class TField>
struct FieldIdentity {
    // The ADDRESS is the identity. Writable though it holds no state: a
    // linker may fold identical read-only objects into one address.
    static FieldIdentityTag tag;
};

template<class TField>
FieldIdentityTag FieldIdentity<TField>::tag;

}  // namespace impl

template<class TField>
constexpr FieldId fieldIdOf() {
    return &impl::FieldIdentity<TField>::tag;
}

// No field, no identity: an undeclared optional column (a table's
// DisplayName) is the void descriptor.
template<>
constexpr FieldId fieldIdOf<void>() {
    return nullptr;
}

// One binding's census, the members in declaration order: field names,
// descriptor identities and offsets within the OWNER - a unit's root or a
// record instance. A sink holding one member's cell reaches the others
// through the offsets: a scalar member's sibling is
// `cell - offsets[self] + offsets[k]`; a unit-hosted column's is the Array
// at `unitBase + offsets[k]`, the cell at the same slot; a column hosted in
// a record element has no base in a cell event. One record per binding;
// its ADDRESS names the binding on every member's census entry and
// introspection record, nullptr on a field that joins none.
struct DeclaredBinding {
    const char* const* fields;
    const FieldId* fieldIds;
    const std::size_t* offsets;
    std::uint32_t length;
};

// An all-or-none binding of two or more reference fields of one owner:
// their cells at one entry are set together or null together - a consumer
// pass nulling one nulls the others, so a binding never half-survives a
// detach, and a validator judges the group. A property of the values of
// one entry's cells (the dispositions speak of lengths).
template<class... TFields>
struct Binding {
    static_assert(sizeof...(TFields) >= 2, "a binding has two or more members - one field binds with nothing");
    static_assert(!impl::AnyOf<std::is_void<TFields>::value...>::value, "a binding names fields - void is no member");
    using Members = TypeList<TFields...>;
    static const char* const kFields[sizeof...(TFields)];
    static const FieldId kFieldIds[sizeof...(TFields)];
    static const std::size_t kOffsets[sizeof...(TFields)];
    static const DeclaredBinding kDeclared;
};

template<class... TFields>
const char* const Binding<TFields...>::kFields[sizeof...(TFields)] = {TFields::name()...};
template<class... TFields>
const FieldId Binding<TFields...>::kFieldIds[sizeof...(TFields)] = {fieldIdOf<TFields>()...};
template<class... TFields>
const std::size_t Binding<TFields...>::kOffsets[sizeof...(TFields)] = {TFields::kOffset...};
template<class... TFields>
const DeclaredBinding Binding<TFields...>::kDeclared = {Binding<TFields...>::kFields,
                                                        Binding<TFields...>::kFieldIds,
                                                        Binding<TFields...>::kOffsets,
                                                        static_cast<std::uint32_t>(sizeof...(TFields))};

template<class... TBindings>
struct BindingList {
    using List = TypeList<TBindings...>;
};

namespace impl {

template<class T>
struct IsDataColumn : std::false_type {};
template<class TF, class... TD>
struct IsDataColumn<DataColumn<TF, TD...>> : std::true_type {};

template<class T>
struct IsRefColumn : std::false_type {};
template<class TF, class... TD>
struct IsRefColumn<RefColumn<TF, TD...>> : std::true_type {};

template<class T>
struct TargetKeyedColumn : std::true_type {};
template<class TF, class... TD>
struct TargetKeyedColumn<RefColumn<TF, TD...>> : std::integral_constant<bool, RefColumn<TF, TD...>::kTargetKeyed> {};

template<class T>
struct RefFlagsOf {
    static const RefFlags value = RefFlags::None;
};
template<class TF, class... TD>
struct RefFlagsOf<RefColumn<TF, TD...>> {
    static const RefFlags value = RefColumn<TF, TD...>::kFlags;
};

template<class T>
struct OwnershipScopeOf {
    static const OwnershipScope value =
        anyOf(RefFlagsOf<T>::value, RefFlags::OwnerRef) ? OwnershipScope::Record : OwnershipScope::None;
};
template<class TF>
struct OwnershipScopeOf<RefColumn<TF, Anchor>> {
    static const OwnershipScope value =
        anyOf(RefColumn<TF, Anchor>::kFlags, RefFlags::OwnerRef) ? OwnershipScope::Entry : OwnershipScope::None;
};

template<class T>
struct TargetObjectTypeOf {
    static const std::uint16_t value = kNoTargetObjectTypeValue;
};
template<class TF, class... TD>
struct TargetObjectTypeOf<RefColumn<TF, TD...>> {
    static const std::uint16_t value = RefColumn<TF, TD...>::kTargetObjectTypeValue;
};

// The structural metadata of ONE column against its owner. A KeyColumn is the
// key: no disposition, never a group member. kKeyParallel is the keyed
// default: an Array Data/Ref column with no disposition follows the key,
// and so does a disposed NESTED column (its disposition speaks of the
// entry's inner lists). Malformed packs (two dispositions) fall to the
// primary - their own static_assert has already fired.
template<class TOwner, bool HasKey, class TColumn>
struct ColumnMetadata {
    static const bool kClassifiedArray = false;
    static const bool kPool = false;
    static const bool kAnchor = false;
    static const bool kParallelTo = false;
    static const bool kMatrix = false;
    static const bool kKeyParallel = false;
    static const bool kDispositionFree = true;
    static const bool kLocalAnchor = true;
    static const std::size_t kAnchorOffset = 0;
    static const std::size_t kColumnAnchorOffset = 0;
    static const bool kRequired = false;
    using AnchorField = void;
    using ColumnAnchorField = void;
};

template<class TOwner, bool HasKey, class TF>
struct ColumnMetadata<TOwner, HasKey, DataColumn<TF>> {
    static const bool kClassifiedArray = IsArrayValue<typename TF::Value>::value;
    static const bool kPool = false;
    static const bool kAnchor = false;
    static const bool kParallelTo = false;
    static const bool kMatrix = false;
    static const bool kKeyParallel = HasKey && kClassifiedArray;
    static const bool kDispositionFree = true;
    static const bool kLocalAnchor = true;
    static const std::size_t kAnchorOffset = 0;
    static const std::size_t kColumnAnchorOffset = 0;
    static const bool kRequired = kKeyParallel;
    using AnchorField = void;
    using ColumnAnchorField = void;
};

template<class TOwner, bool HasKey, class TF>
struct ColumnMetadata<TOwner, HasKey, DataColumn<TF, Pool>> {
    static const bool kClassifiedArray = IsArrayValue<typename TF::Value>::value;
    static const bool kPool = true;
    static const bool kAnchor = false;
    static const bool kParallelTo = false;
    static const bool kMatrix = false;
    static const bool kKeyParallel = false;
    static const bool kDispositionFree = false;
    static const bool kLocalAnchor = true;
    static const std::size_t kAnchorOffset = 0;
    static const std::size_t kColumnAnchorOffset = 0;
    static const bool kRequired = false;
    using AnchorField = void;
    using ColumnAnchorField = void;
};

template<class TOwner, bool HasKey, class TF>
struct ColumnMetadata<TOwner, HasKey, DataColumn<TF, Anchor>> {
    static const bool kClassifiedArray = IsArrayValue<typename TF::Value>::value;
    static const bool kPool = false;
    static const bool kAnchor = true;
    static const bool kParallelTo = false;
    static const bool kMatrix = false;
    static const bool kKeyParallel = HasKey && kClassifiedArray;
    static const bool kDispositionFree = false;
    static const bool kLocalAnchor = true;
    static const std::size_t kAnchorOffset = 0;
    static const std::size_t kColumnAnchorOffset = 0;
    static const bool kRequired = false;
    using AnchorField = void;
    using ColumnAnchorField = void;
};

// A disposition's trailing tag, refused at the declaration as a base of the
// column's metadata (a base instantiates with the metadata; a member's
// initializer would not).
template<class... TRequired>
struct RequiredMetadata {
    static_assert(sizeof...(TRequired) == 0, "ParallelTo and Matrix take Required and nothing else, once");
    static const bool kRequired = false;
};

template<>
struct RequiredMetadata<Required> {
    static const bool kRequired = true;
};

// The column a ParallelTo or Matrix names; the Anchor and Pool tags are
// dispositions, not columns.
template<class TAnchorField, bool Tag = std::is_same<TAnchorField, Anchor>::value || std::is_same<TAnchorField, Pool>::value>
struct ParallelToEndpoint {
    typedef typename TAnchorField::Owner Owner;
    static const std::size_t kOffset = TAnchorField::kOffset;
};

template<class TAnchorField>
struct ParallelToEndpoint<TAnchorField, true> {
    static_assert(sizeof(TAnchorField) == 0u,
                  "ParallelTo and Matrix name anchor columns - Anchor and Pool are dispositions, not columns");
    typedef void Owner;
    static const std::size_t kOffset = 0;
};

template<class TOwner, bool HasKey, class TF, class TA, class... TR>
struct ColumnMetadata<TOwner, HasKey, DataColumn<TF, ParallelTo<TA, TR...>>> : RequiredMetadata<TR...> {
    typedef ParallelToEndpoint<TA> Endpoint;
    static const bool kClassifiedArray = IsArrayValue<typename TF::Value>::value;
    static const bool kPool = false;
    static const bool kAnchor = false;
    static const bool kParallelTo = true;
    static const bool kMatrix = false;
    static const bool kKeyParallel = HasKey && kClassifiedArray;
    static const bool kDispositionFree = false;
    static const bool kLocalAnchor = std::is_same<typename Endpoint::Owner, TOwner>::value;
    static const std::size_t kAnchorOffset = Endpoint::kOffset;
    static const std::size_t kColumnAnchorOffset = 0;
    using AnchorField = TA;
    using ColumnAnchorField = void;
};

template<class TOwner, bool HasKey, class TF, class TR, class TC, class... TQ>
struct ColumnMetadata<TOwner, HasKey, DataColumn<TF, Matrix<TR, TC, TQ...>>> : RequiredMetadata<TQ...> {
    typedef ParallelToEndpoint<TR> Rows;
    typedef ParallelToEndpoint<TC> Columns;
    static const bool kClassifiedArray = IsArrayValue<typename TF::Value>::value;
    static const bool kPool = false;
    static const bool kAnchor = false;
    static const bool kParallelTo = false;
    static const bool kMatrix = true;
    static const bool kKeyParallel = HasKey && kClassifiedArray;
    static const bool kDispositionFree = false;
    static const bool kLocalAnchor =
        std::is_same<typename Rows::Owner, TOwner>::value && std::is_same<typename Columns::Owner, TOwner>::value;
    static const std::size_t kAnchorOffset = Rows::kOffset;
    static const std::size_t kColumnAnchorOffset = Columns::kOffset;
    using AnchorField = TR;
    using ColumnAnchorField = TC;
};

template<class TOwner, bool HasKey, class TF, class... TD>
struct ColumnMetadata<TOwner, HasKey, RefColumn<TF, TD...>> : ColumnMetadata<TOwner, HasKey, DataColumn<TF, TD...>> {};

// A member is declared by AT MOST ONE column: a duplicate would join the
// derived tables once per occurrence and be edited that many times by the
// propagation engines, whose all-or-nothing sequencing assumes each member
// edits exactly once. Enforced at the declaration, never repaired
// downstream.
template<std::size_t Offset, class... TColumns>
struct OffsetOccurrences;

template<std::size_t Offset>
struct OffsetOccurrences<Offset> {
    static const std::size_t value = 0;
};

template<std::size_t Offset, class THead, class... TTail>
struct OffsetOccurrences<Offset, THead, TTail...> {
    static const std::size_t value = (THead::kOffset == Offset ? 1u : 0u) + OffsetOccurrences<Offset, TTail...>::value;
};

template<class... TColumns>
struct ColumnOffsetsUnique;

template<>
struct ColumnOffsetsUnique<> {
    static const bool value = true;
};

template<class THead, class... TTail>
struct ColumnOffsetsUnique<THead, TTail...> {
    static const bool value = OffsetOccurrences<THead::kOffset, TTail...>::value == 0 && ColumnOffsetsUnique<TTail...>::value;
};

// Pack census: key offset and per-type counts.
template<class... TColumns>
struct ColumnPackInfo;

template<>
struct ColumnPackInfo<> {
    static const std::size_t kNumKeys = 0;
    static const std::size_t kNumRefs = 0;
    static const std::size_t kKeyOffset = 0;
};

template<class THead, class... TTail>
struct ColumnPackInfo<THead, TTail...> {
    typedef ColumnPackInfo<TTail...> Rest;
    static const std::size_t kNumKeys = (IsKeyColumn<THead>::value ? 1u : 0u) + Rest::kNumKeys;
    static const std::size_t kNumRefs = (IsRefColumn<THead>::value ? 1u : 0u) + Rest::kNumRefs;
    static const std::size_t kKeyOffset = IsKeyColumn<THead>::value ? THead::kOffset : Rest::kKeyOffset;
};

// Is `Offset` an Anchor column of the pack?
template<class TOwner, std::size_t Offset, class... TColumns>
struct OffsetIsAnchor;

template<class TOwner, std::size_t Offset>
struct OffsetIsAnchor<TOwner, Offset> {
    static const bool value = false;
};

template<class TOwner, std::size_t Offset, class THead, class... TTail>
struct OffsetIsAnchor<TOwner, Offset, THead, TTail...> {
    static const bool value = (THead::kOffset == Offset && ColumnMetadata<TOwner, false, THead>::kAnchor) ||
                              OffsetIsAnchor<TOwner, Offset, TTail...>::value;
};

// The list a group edits: the column's value on a keyless owner, the
// entry's inner list beside a key.
template<class TValue, bool HasKey>
struct GroupListOfBare {
    using type = TValue;
};

template<class U>
struct GroupListOfBare<Array<U>, true> {
    using type = typename std::remove_cv<U>::type;
};

template<class TValue, bool HasKey>
struct GroupListOf : GroupListOfBare<typename std::remove_cv<TValue>::type, HasKey> {};

template<class T>
struct IsNestedArrayBare : std::false_type {};
template<class U>
struct IsNestedArrayBare<Array<Array<U>>> : std::true_type {};

template<class T>
struct IsNestedArray : IsNestedArrayBare<typename std::remove_cv<T>::type> {};

// The structural rules over one owner's whole pack, one bit a rule; a set
// bit is a rule every column keeps.
enum class DispositionRules : std::uint32_t {
    None = 0u,
    KeyedDispositionsNested = 1u << 0,
    KeylessArraysDisposed = 1u << 1,
    AnchorsLocal = 1u << 2,
    AnchorsAreAnchors = 1u << 3,
    MatrixAxesDistinct = 1u << 4,
    // A matrix cell is a scalar: the column edit compacts a column out of
    // every row.
    MatrixCells = 1u << 5,
    OwnerRefOnAnchors = 1u << 6,
    ErasedWithTargetOnEntries = 1u << 7,
    All = (1u << 8) - 1u,
};

constexpr DispositionRules operator|(DispositionRules a, DispositionRules b) {
    return static_cast<DispositionRules>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

constexpr DispositionRules operator&(DispositionRules a, DispositionRules b) {
    return static_cast<DispositionRules>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}

constexpr bool anyOf(DispositionRules rules, DispositionRules query) {
    return (static_cast<std::uint32_t>(rules) & static_cast<std::uint32_t>(query)) != 0u;
}

// Constexpr functions, not class templates: a function evaluated only in
// constant expressions leaves no debug record of its arguments. A list
// travels as a null pointer to it: the v140 front end cannot value-initialize
// an empty class inside a constant expression.
template<class TOwner, bool HasKey, class THead, class... TAll>
constexpr DispositionRules columnDispositionRules(const TypeList<TAll...>*) {
    typedef ColumnMetadata<TOwner, HasKey, THead> Head;
    return ((!HasKey || !(Head::kAnchor || Head::kParallelTo || Head::kMatrix) ||
             IsNestedArray<typename THead::Field::Value>::value)
                ? DispositionRules::KeyedDispositionsNested
                : DispositionRules::None) |
           ((HasKey || !Head::kClassifiedArray || !Head::kDispositionFree) ? DispositionRules::KeylessArraysDisposed
                                                                           : DispositionRules::None) |
           (Head::kLocalAnchor ? DispositionRules::AnchorsLocal : DispositionRules::None) |
           (((!(Head::kParallelTo || Head::kMatrix) || OffsetIsAnchor<TOwner, Head::kAnchorOffset, TAll...>::value) &&
             (!Head::kMatrix || OffsetIsAnchor<TOwner, Head::kColumnAnchorOffset, TAll...>::value))
                ? DispositionRules::AnchorsAreAnchors
                : DispositionRules::None) |
           ((!Head::kMatrix || Head::kAnchorOffset != Head::kColumnAnchorOffset) ? DispositionRules::MatrixAxesDistinct
                                                                                 : DispositionRules::None) |
           ((!Head::kMatrix || IsScalarList<typename GroupListOf<typename THead::Field::Value, HasKey>::type>::value)
                ? DispositionRules::MatrixCells
                : DispositionRules::None) |
           ((!anyOf(RefFlagsOf<THead>::value, RefFlags::OwnerRef) || !(Head::kParallelTo || Head::kPool || Head::kMatrix))
                ? DispositionRules::OwnerRefOnAnchors
                : DispositionRules::None) |
           ((!anyOf(RefFlagsOf<THead>::value, RefFlags::ErasedWithTarget) ||
             (!Head::kPool && (!HasKey || IsNestedArray<typename THead::Field::Value>::value)))
                ? DispositionRules::ErasedWithTargetOnEntries
                : DispositionRules::None);
}

template<class TOwner, bool HasKey, class... TAll>
constexpr DispositionRules dispositionRulesOf(const TypeList<TAll...>*, const TypeList<>*) {
    return DispositionRules::All;
}

template<class TOwner, bool HasKey, class... TAll, class THead, class... TTail>
constexpr DispositionRules dispositionRulesOf(const TypeList<TAll...>* all, const TypeList<THead, TTail...>*) {
    return columnDispositionRules<TOwner, HasKey, THead>(all) &
           dispositionRulesOf<TOwner, HasKey>(all, static_cast<const TypeList<TTail...>*>(nullptr));
}

template<class TOwner, bool HasKey, class... TColumns>
constexpr DispositionRules dispositionRulesOf(const TypeList<TColumns...>* columns) {
    return dispositionRulesOf<TOwner, HasKey>(columns, columns);
}

// Judges the rules when Columns completes it: v140 evaluates a static_assert's
// call with dependent template arguments in the uninstantiated template and
// defers one over a member of the current instantiation. Named by no member of
// an emitted class, it leaves one constant record and no class record.
template<class TOwner, bool HasKey, class TColumnList>
struct DispositionRulesOf {
    static const DispositionRules kRules = dispositionRulesOf<TOwner, HasKey>(static_cast<const TColumnList*>(nullptr));
    static_assert(anyOf(kRules, DispositionRules::KeyedDispositionsNested),
                  "beside a key Anchor, ParallelTo and Matrix sit on an Array<Array<U>> column and speak of the entry's inner "
                  "lists - a keyed table's own anchor is its key, Pool opts out");
    static_assert(anyOf(kRules, DispositionRules::KeylessArraysDisposed),
                  "on a keyless owner every Array column declares its group: ParallelTo<anchor column>, Matrix<rows anchor, "
                  "columns anchor>, Anchor or Pool");
    static_assert(anyOf(kRules, DispositionRules::AnchorsLocal),
                  "ParallelTo and Matrix name local Anchor columns - a foreign field anchors no group here");
    static_assert(anyOf(kRules, DispositionRules::AnchorsAreAnchors),
                  "ParallelTo and Matrix name Anchor columns - a dependent, a matrix or a plain field heads no group");
    static_assert(anyOf(kRules, DispositionRules::MatrixAxesDistinct),
                  "a Matrix names two distinct anchors - one column cannot be both axes");
    static_assert(anyOf(kRules, DispositionRules::MatrixCells),
                  "a Matrix holds scalar cells (arithmetic or enum) in one flat list - the column edit moves them byte-wise");
    static_assert(anyOf(kRules, DispositionRules::OwnerRefOnAnchors),
                  "an OwnerRef names what its entry belongs to: a key-parallel or scalar column or the group's Anchor carries "
                  "it - a dependent, a matrix or a pool does not");
    static_assert(anyOf(kRules, DispositionRules::ErasedWithTargetOnEntries),
                  "ErasedWithTarget erases an entry: a record's scalar cell, a keyless group's row or list element, a keyed "
                  "entry's inner list element - never a keyed row through its own column, never a pool");
};

// The KeyColumn's descriptor, or void on keyless owners: the typed key
// access (KeyField::Value is the SlotMap type), so no consumer binds the
// key to a member SPELLING.
template<class... TColumns>
struct KeyFieldOf;

template<>
struct KeyFieldOf<> {
    using type = void;
};

template<class THead, class... TTail>
struct KeyFieldOf<THead, TTail...> {
    using type =
        typename std::conditional<IsKeyColumn<THead>::value, typename THead::Field, typename KeyFieldOf<TTail...>::type>::type;
};

template<std::size_t... Vs>
struct OffsetPack {};

template<class TOwner, std::size_t Key, class TPack, class... TColumns>
struct GatherParallel;

template<class TOwner, std::size_t Key, std::size_t... Vs>
struct GatherParallel<TOwner, Key, OffsetPack<Vs...>> {
    typedef ParallelColumns<TOwner, Key, Vs...> type;
};

// The derived propagation table: the key-parallel columns, declaration
// order preserved. The key itself is the table's spine and Pool storage is
// not entry-parallel - both stay out.
template<class TOwner, std::size_t Key, std::size_t... Vs, class THead, class... TTail>
struct GatherParallel<TOwner, Key, OffsetPack<Vs...>, THead, TTail...> {
    static const bool kInTable = ColumnMetadata<TOwner, true, THead>::kKeyParallel;
    typedef typename std::conditional<kInTable,
                                      GatherParallel<TOwner, Key, OffsetPack<Vs..., THead::kOffset>, TTail...>,
                                      GatherParallel<TOwner, Key, OffsetPack<Vs...>, TTail...>>::type Next;
    typedef typename Next::type type;
};

// The anchor table: every Anchor column, every ParallelTo dependent and
// every Matrix, each entry carrying its group's anchor offset (an anchor
// names itself; a matrix names its rows anchor and, beside it, its columns
// anchor). An owner can hold several independent groups, selected by EXACT
// ANCHOR; the propagation engine edits one group per verb. On a keyless
// owner the table's members are the owner's; beside a key they are the
// entry's inner lists, one group per entry.
template<class TOwner, bool HasKey, class TColumn>
struct IsAnchorColumn {
    typedef ColumnMetadata<TOwner, HasKey, TColumn> Structure;
    static const bool value = Structure::kAnchor || Structure::kParallelTo || Structure::kMatrix;
};

template<class TOwner, bool HasKey, class... TColumns>
struct NumAnchorColumns : CountOf<IsAnchorColumn<TOwner, HasKey, TColumns>::value...> {};

// A record declares at most one scalar OwnerRef column - a second would
// make attribution depend on declaration order. (An anchor group's one
// OwnerRef source is its Anchor, by kOwnerRefOnAnchors.)
template<class T>
struct IsScalarOwnerRefColumn : std::false_type {};

template<class TF, class... TD>
struct IsScalarOwnerRefColumn<RefColumn<TF, TD...>>
    : std::integral_constant<bool,
                             std::is_same<typename std::remove_cv<typename TF::Value>::type, PersistentId>::value &&
                                 anyOf(RefColumn<TF, TD...>::kFlags, RefFlags::OwnerRef)> {};

// A scalar column that erases its record with the object it names: the
// record's own OwnerRef (the record goes with its owner) or an
// ErasedWithTarget cell. The table walks erase such a record from the
// Array it is an element of; a record held otherwise has no array to be
// erased from, so declaration conformance rejects a scalar ErasedWithTarget
// there (an OwnerRef projects like any cell wherever the record sits).
template<class T>
struct IsScalarErasingColumn : std::false_type {};

template<class TF, class... TD>
struct IsScalarErasingColumn<RefColumn<TF, TD...>>
    : std::integral_constant<bool,
                             std::is_same<typename std::remove_cv<typename TF::Value>::type, PersistentId>::value &&
                                 anyOf(RefColumn<TF, TD...>::kFlags, RefFlags::OwnerRef | RefFlags::ErasedWithTarget)> {};

template<class T>
struct IsScalarErasedWithTargetColumn : std::false_type {};

template<class TF, class... TD>
struct IsScalarErasedWithTargetColumn<RefColumn<TF, TD...>>
    : std::integral_constant<bool,
                             std::is_same<typename std::remove_cv<typename TF::Value>::type, PersistentId>::value &&
                                 anyOf(RefColumn<TF, TD...>::kFlags, RefFlags::ErasedWithTarget)> {};

// Annotation detection.
template<class T>
struct IsDisplayName : std::false_type {};
template<>
struct IsDisplayName<DisplayName> : std::true_type {};

template<class T>
struct IsNamePolicy : std::false_type {};
template<NameUniqueness U>
struct IsNamePolicy<NamePolicy<U>> : std::true_type {};

template<class T>
struct IsDescription : std::false_type {};
template<class TF, class TVia, class TS, class TT>
struct IsDescription<CorrespondsTo<TF, TVia, TS, TT>> : std::true_type {};
template<class TF, class TVia, class TS, class TT>
struct IsDescription<IndicesInto<TF, TVia, TS, TT>> : std::true_type {};

template<class T>
struct IsAnnotation : std::integral_constant<bool, IsDisplayName<T>::value || IsNamePolicy<T>::value || IsDescription<T>::value> {
};

template<class... TAnnotations>
struct PackNameUniqueness;

template<>
struct PackNameUniqueness<> {
    static const NameUniqueness value = NameUniqueness::None;
};

template<class THead, class... TTail>
struct PackNameUniqueness<THead, TTail...> {
    static const NameUniqueness value = PackNameUniqueness<TTail...>::value;
};

template<NameUniqueness U, class... TTail>
struct PackNameUniqueness<NamePolicy<U>, TTail...> {
    static const NameUniqueness value = NamePolicy<U>::kUniqueness;
};

}  // namespace impl

// Consumer annotations of one field. Absent = no annotation; a schema
// differing only in Metadata derives identical engine tables.
template<class... TAnnotations>
struct MetadataList {
    static_assert(impl::AllOf<impl::IsAnnotation<TAnnotations>::value...>::value,
                  "unknown type in a MetadataList - an annotation is DisplayName, NamePolicy<...>, CorrespondsTo<...> or "
                  "IndicesInto<...>; dispositions belong in Column, reference tags in Reference");
    static_assert(impl::CountOf<impl::IsNamePolicy<TAnnotations>::value...>::value == 0 ||
                      impl::CountOf<impl::IsDisplayName<TAnnotations>::value...>::value == 1,
                  "NamePolicy qualifies DisplayName - beside any other annotation it would declare nothing");
    static_assert(impl::CountOf<impl::IsDisplayName<TAnnotations>::value...>::value <= 1 &&
                      impl::CountOf<impl::IsNamePolicy<TAnnotations>::value...>::value <= 1,
                  "a MetadataList states DisplayName and NamePolicy at most once");

    using Annotations = TypeList<TAnnotations...>;
    static const bool kDisplayName = impl::CountOf<impl::IsDisplayName<TAnnotations>::value...>::value == 1;
    static const NameUniqueness kNameUniqueness = impl::PackNameUniqueness<TAnnotations...>::value;
    static const std::size_t kNumDescriptions = impl::CountOf<impl::IsDescription<TAnnotations>::value...>::value;
};

template<class... TAnnotations>
const bool MetadataList<TAnnotations...>::kDisplayName;
template<class... TAnnotations>
const NameUniqueness MetadataList<TAnnotations...>::kNameUniqueness;
template<class... TAnnotations>
const std::size_t MetadataList<TAnnotations...>::kNumDescriptions;

namespace impl {

template<class TField, bool Declared = DeclaresMetadata<TField>::value>
struct MetadataOf {
    using type = MetadataList<>;
};

template<class TField>
struct MetadataOf<TField, true> {
    using type = typename TField::Metadata;
};

template<class T, bool Described = HasDescribedFields<T>::value>
struct OwnerHasKey {
    static const bool value = false;
};

template<class T>
struct OwnerHasKey<T, true> {
    static const bool value = KeyColumnIn<typename Reflect<T>::Fields::List>::kFound;
};

// The object type a described type's ids assign - its KeyColumn field's, the
// domain Target<T> names; kNoTargetObjectTypeValue for a keyless or
// undescribed owner, a SlotMap-valued member that is no key included.
template<class T, bool Keyed = OwnerHasKey<T>::value>
struct OwnObjectTypeValue {
    static const std::uint16_t value = kNoTargetObjectTypeValue;
};

template<class T>
struct OwnObjectTypeValue<T, true> {
    static const std::uint16_t value = SlotMapObjectTypeValue<
        typename FieldValueOrVoid<typename KeyFieldIn<typename Reflect<T>::Fields::List>::type>::type>::value;
};

// A descriptor is one of its owner's declared fields; a stray descriptor
// with the right Owner joins no table.
template<class TField, class TOwner, bool Described = HasDescribedFields<TOwner>::value>
struct FieldDeclaredBy {
    static const bool value = false;
};

template<class TField, class TOwner>
struct FieldDeclaredBy<TField, TOwner, true> {
    static const bool value = Contains<TField, typename Reflect<TOwner>::Fields::List>::value;
};

// A field's column metadata read from its own Column alias (none: a plain
// field, never a group member), against ITS owner.
template<class TField, bool Declared = DeclaresColumn<TField>::value>
struct FieldColumnMetadata : ColumnMetadata<typename TField::Owner, false, void> {};

template<class TField>
struct FieldColumnMetadata<TField, true>
    : ColumnMetadata<typename TField::Owner, OwnerHasKey<typename TField::Owner>::value, typename TField::Column> {
    typedef ColumnMetadata<typename TField::Owner, OwnerHasKey<typename TField::Owner>::value, typename TField::Column> Structure;
    // One disposition per column (ColumnPackConformance), so at most one
    // of the four is true and every reader may test them in any order;
    // kKeyParallel is the outer level beside a key, not a disposition.
    static_assert(static_cast<int>(Structure::kMatrix) + static_cast<int>(Structure::kAnchor) +
                          static_cast<int>(Structure::kParallelTo) + static_cast<int>(Structure::kPool) <=
                      1,
                  "a column names at most one disposition");
};

// The sequence a description scope selects on a field: the field's Value
// (WholeField) or its outer element (EntryValue, key-parallel Array columns
// of keyed owners only). Operand is void for an unsupported selection.
template<class TField, class TScope>
struct ScopeSelection {
    static const bool kKnownScope = false;
    static const bool kSelects = false;
    using Operand = void;
};

template<class TField>
struct ScopeSelection<TField, WholeField> {
    static const bool kKnownScope = true;
    static const bool kSelects = true;
    using Operand = typename std::remove_cv<typename TField::Value>::type;
};

template<class TValue, bool KeyParallel>
struct EntryOperandOf {
    using type = void;
};

template<class U>
struct EntryOperandOf<Array<U>, true> {
    using type = typename std::remove_cv<U>::type;
};

template<class TField>
struct ScopeSelection<TField, EntryValue> {
    static const bool kKnownScope = true;
    static const bool kSelects = FieldColumnMetadata<TField>::kKeyParallel;
    using Operand = typename EntryOperandOf<typename std::remove_cv<typename TField::Value>::type, kSelects>::type;
};

// An index element is an unsigned integer that is no character type:
// unsigned char stays admitted as the one-byte index (std::uint8_t).
template<class T>
struct IsCharacterType : std::integral_constant<bool,
                                                std::is_same<T, char>::value || std::is_same<T, wchar_t>::value ||
                                                    std::is_same<T, char16_t>::value || std::is_same<T, char32_t>::value> {};

template<class T>
struct IsIndexElement : std::integral_constant<bool,
                                               std::is_integral<T>::value && std::is_unsigned<T>::value &&
                                                   !std::is_same<T, bool>::value && !IsCharacterType<T>::value> {};

template<class TOperand>
struct OperandElement {
    static const bool kSequence = false;
    static const bool kIndexSequence = false;
};

template<class U>
struct OperandElement<Array<U>> {
    static const bool kSequence = true;
    static const bool kIndexSequence = IsIndexElement<typename std::remove_cv<U>::type>::value;
};

// An edge holds one id per entry: a scalar PersistentId (a record's own
// reference) or a flat Array<PersistentId> following its owner's key or
// anchor - never a nested list, never a Pool.
template<class TRefField, bool Declared = DeclaresColumn<TRefField>::value>
struct ViaReferenceOf {
    static const bool kReference = false;
    static const bool kEdgeShape = false;
    static const std::uint16_t kTargetObjectTypeValue = kNoTargetObjectTypeValue;
};

template<class TRefField>
struct ViaReferenceOf<TRefField, true> {
    typedef typename std::remove_cv<typename TRefField::Value>::type Value;
    static const bool kReference = IsRefColumn<typename TRefField::Column>::value;
    static const bool kEdgeShape = std::is_same<Value, PersistentId>::value ||
                                   (std::is_same<Value, Array<PersistentId>>::value && !FieldColumnMetadata<TRefField>::kPool);
    static const std::uint16_t kTargetObjectTypeValue = TargetObjectTypeOf<typename TRefField::Column>::value;
};

// A Via edge judged for a (source owner, foreign owner) pair: a Forward
// edge is a RefColumn of the source, a Reverse edge one of the foreign
// owner pointing at the source's key; a declared Target names the other
// side when that side is a keyed table (only a provable mismatch rejects).
template<class TVia, class TSourceOwner, class TForeignOwner>
struct ViaConformance {
    static const bool kDirectionKnown = false;
    static const bool kReference = false;
    static const bool kEdgeShape = false;
    static const bool kEndpointOwner = false;
    static const bool kReverseAtKey = false;
    static const bool kTargetAgrees = false;
};

template<class TDirection, class TRefField, class TSourceOwner, class TForeignOwner>
struct ViaConformance<Via<TDirection, TRefField>, TSourceOwner, TForeignOwner> {
    typedef ViaReferenceOf<TRefField> Edge;
    static const bool kForward = std::is_same<TDirection, Forward>::value;
    static const bool kDirectionKnown = kForward || std::is_same<TDirection, Reverse>::value;
    static const bool kReference = Edge::kReference;
    static const bool kEdgeShape = Edge::kEdgeShape;
    static const bool kEndpointOwner =
        kForward ? FieldDeclaredBy<TRefField, TSourceOwner>::value : FieldDeclaredBy<TRefField, TForeignOwner>::value;
    static const bool kReverseAtKey = kForward || OwnerHasKey<TSourceOwner>::value;
    static const std::uint16_t kOtherSide =
        kForward ? OwnObjectTypeValue<TForeignOwner>::value : OwnObjectTypeValue<TSourceOwner>::value;
    static const bool kTargetAgrees = Edge::kTargetObjectTypeValue == kNoTargetObjectTypeValue ||
                                      kOtherSide == kNoTargetObjectTypeValue || Edge::kTargetObjectTypeValue == kOtherSide;
};

// The rules of one description against its source field; a non-description
// annotation passes them all.
template<class TSourceField, class TAnnotation>
struct DescriptionMetadata {
    static const bool kDistinctOwners = true;
    static const bool kForeignDeclared = true;
    static const bool kDirectionKnown = true;
    static const bool kReference = true;
    static const bool kEdgeShape = true;
    static const bool kEndpointOwner = true;
    static const bool kReverseAtKey = true;
    static const bool kTargetAgrees = true;
    static const bool kScopesKnown = true;
    static const bool kSelects = true;
    static const bool kSequences = true;
    static const bool kIndexSequence = true;
};

template<class TSourceField, class TForeignField, class TVia, class TSourceScope, class TTargetScope, bool Indices>
struct DescriptionRules {
    typedef ScopeSelection<TSourceField, TSourceScope> Source;
    typedef ScopeSelection<TForeignField, TTargetScope> Foreign;
    typedef ViaConformance<TVia, typename TSourceField::Owner, typename TForeignField::Owner> Edge;
    static const bool kDistinctOwners = !std::is_same<typename TSourceField::Owner, typename TForeignField::Owner>::value;
    static const bool kForeignDeclared = FieldDeclaredBy<TForeignField, typename TForeignField::Owner>::value;
    static const bool kDirectionKnown = Edge::kDirectionKnown;
    static const bool kReference = Edge::kReference;
    static const bool kEdgeShape = Edge::kEdgeShape;
    static const bool kEndpointOwner = Edge::kEndpointOwner;
    static const bool kReverseAtKey = Edge::kReverseAtKey;
    static const bool kTargetAgrees = Edge::kTargetAgrees;
    static const bool kScopesKnown = Source::kKnownScope && Foreign::kKnownScope;
    static const bool kSelects = Source::kSelects && Foreign::kSelects;
    static const bool kSequences =
        OperandElement<typename Source::Operand>::kSequence && OperandElement<typename Foreign::Operand>::kSequence;
    static const bool kIndexSequence = !Indices || OperandElement<typename Source::Operand>::kIndexSequence;
};

template<class TSourceField, class TF, class TVia, class TS, class TT>
struct DescriptionMetadata<TSourceField, CorrespondsTo<TF, TVia, TS, TT>>
    : DescriptionRules<TSourceField, TF, TVia, TS, TT, false> {};

template<class TSourceField, class TF, class TVia, class TS, class TT>
struct DescriptionMetadata<TSourceField, IndicesInto<TF, TVia, TS, TT>> : DescriptionRules<TSourceField, TF, TVia, TS, TT, true> {
};

template<class TField, class TList>
struct DescriptionsConform;

template<class TField, class... TAnnotations>
struct DescriptionsConform<TField, TypeList<TAnnotations...>> {
    static const bool kDistinctOwners = AllOf<DescriptionMetadata<TField, TAnnotations>::kDistinctOwners...>::value;
    static const bool kForeignDeclared = AllOf<DescriptionMetadata<TField, TAnnotations>::kForeignDeclared...>::value;
    static const bool kDirectionKnown = AllOf<DescriptionMetadata<TField, TAnnotations>::kDirectionKnown...>::value;
    static const bool kReference = AllOf<DescriptionMetadata<TField, TAnnotations>::kReference...>::value;
    static const bool kEdgeShape = AllOf<DescriptionMetadata<TField, TAnnotations>::kEdgeShape...>::value;
    static const bool kEndpointOwner = AllOf<DescriptionMetadata<TField, TAnnotations>::kEndpointOwner...>::value;
    static const bool kReverseAtKey = AllOf<DescriptionMetadata<TField, TAnnotations>::kReverseAtKey...>::value;
    static const bool kTargetAgrees = AllOf<DescriptionMetadata<TField, TAnnotations>::kTargetAgrees...>::value;
    static const bool kScopesKnown = AllOf<DescriptionMetadata<TField, TAnnotations>::kScopesKnown...>::value;
    static const bool kSelects = AllOf<DescriptionMetadata<TField, TAnnotations>::kSelects...>::value;
    static const bool kSequences = AllOf<DescriptionMetadata<TField, TAnnotations>::kSequences...>::value;
    static const bool kIndexSequence = AllOf<DescriptionMetadata<TField, TAnnotations>::kIndexSequence...>::value;
};

// DisplayName selects a keyed table's key-parallel Array<String> DataColumn.
template<class TField, bool Declared = DeclaresColumn<TField>::value>
struct DisplayNameAdmissible {
    static const bool value = false;
};

template<class TField>
struct DisplayNameAdmissible<TField, true> {
    static const bool value = IsDataColumn<typename TField::Column>::value &&
                              std::is_same<typename std::remove_cv<typename TField::Value>::type, Array<Array<char>>>::value &&
                              FieldColumnMetadata<TField>::kKeyParallel;
};

template<class TField, bool Declared = DeclaresColumn<TField>::value>
struct ColumnOffsetOf {
    static const std::size_t value = 0;
};

template<class TField>
struct ColumnOffsetOf<TField, true> {
    static const std::size_t value = TField::Column::kOffset;
};

template<class TField, bool Declared = DeclaresColumn<TField>::value>
struct FieldColumnIsReference : std::false_type {};

template<class TField>
struct FieldColumnIsReference<TField, true> : IsRefColumn<typename TField::Column> {};

template<typename T>
class DeclaresBindings {
private:
    template<typename U>
    static auto detect(int) -> decltype(static_cast<typename Reflect<U>::Bindings*>(nullptr), std::true_type());

    template<typename>
    static std::false_type detect(...);

public:
    static const bool value = decltype(detect<T>(0))::value;
};

// Reflect<Owner>::Bindings, the empty list when undeclared.
template<class TOwner, bool Declared = DeclaresBindings<TOwner>::value>
struct BindingsOf {
    using List = TypeList<>;
};

template<class TOwner>
struct BindingsOf<TOwner, true> {
    using List = typename Reflect<TOwner>::Bindings::List;
};

// The binding a field is a member of; void when it joins none.
template<class TField, class TBindings>
struct BindingIn;

template<class TField>
struct BindingIn<TField, TypeList<>> {
    using type = void;
};

template<class TField, class THead, class... TTail>
struct BindingIn<TField, TypeList<THead, TTail...>> {
    using type = typename std::conditional<Contains<TField, typename THead::Members>::value,
                                           THead,
                                           typename BindingIn<TField, TypeList<TTail...>>::type>::type;
};

template<class TField>
struct BindingOfField : BindingIn<TField, typename BindingsOf<typename TField::Owner>::List> {};

template<class TBinding>
struct BindingRecordOf {
    static constexpr const DeclaredBinding* declared() {
        return &TBinding::kDeclared;
    }
};

template<>
struct BindingRecordOf<void> {
    static constexpr const DeclaredBinding* declared() {
        return nullptr;
    }
};

// The spine a member's cells follow, one cell per entry: the owner for a
// scalar cell, the key for a key-parallel flat column, the anchor's offset
// for an Anchor column or a Required dependent; kNoSpine otherwise.
static const std::size_t kKeySpine = static_cast<std::size_t>(-1);
static const std::size_t kScalarSpine = static_cast<std::size_t>(-2);
static const std::size_t kNoSpine = static_cast<std::size_t>(-3);

template<class TField, bool Declared = DeclaresColumn<TField>::value>
struct BindingMemberOf {
    static const bool kReference = false;
    static const bool kPlainEdge = false;
    static const std::size_t kSpine = kNoSpine;
};

template<class TField>
struct BindingMemberOf<TField, true> {
    typedef FieldColumnMetadata<TField> Structure;
    typedef typename std::remove_cv<typename TField::Value>::type Value;
    static const bool kReference = IsRefColumn<typename TField::Column>::value;
    static const bool kPlainEdge = !anyOf(RefFlagsOf<typename TField::Column>::value,
                                          RefFlags::OwnerRef | RefFlags::OwnedList | RefFlags::Pairing | RefFlags::ParentRef |
                                              RefFlags::ErasedWithTarget | RefFlags::AllowUnresolved | RefFlags::SelfEdgeIsRoot);
    static const bool kFlat = std::is_same<Value, Array<PersistentId>>::value;
    static const std::size_t kSpine = std::is_same<Value, PersistentId>::value                 ? kScalarSpine
                                      : !kFlat                                                 ? kNoSpine
                                      : Structure::kKeyParallel && Structure::kDispositionFree ? kKeySpine
                                      : Structure::kAnchor                                     ? TField::kOffset
                                      : Structure::kParallelTo && Structure::kRequired         ? Structure::kAnchorOffset
                                                                                               : kNoSpine;
};

template<class TOwner, class TMembers>
struct MembersConformance {
    static const bool kOwnFields = true;
    static const bool kReferences = true;
    static const bool kPlainEdges = true;
    static const bool kOneSpine = true;
    static const bool kDistinct = true;
};

template<class TOwner, class THead, class... TTail>
struct MembersConformance<TOwner, TypeList<THead, TTail...>> {
    static const bool kOwnFields = AllOf<FieldDeclaredBy<THead, TOwner>::value, FieldDeclaredBy<TTail, TOwner>::value...>::value;
    static const bool kReferences = AllOf<BindingMemberOf<THead>::kReference, BindingMemberOf<TTail>::kReference...>::value;
    static const bool kPlainEdges = AllOf<BindingMemberOf<THead>::kPlainEdge, BindingMemberOf<TTail>::kPlainEdge...>::value;
    static const bool kOneSpine = BindingMemberOf<THead>::kSpine != kNoSpine &&
                                  AllOf<(BindingMemberOf<TTail>::kSpine == BindingMemberOf<THead>::kSpine)...>::value;
    static const bool kDistinct = Unique<TypeList<THead, TTail...>>::value;
};

// Read through the binding's Members so the binding's own refusals (member
// count, void) fire with the owner's.
template<class TOwner, class TBinding>
struct BindingConformance : MembersConformance<TOwner, typename TBinding::Members> {};

template<class TField, class TBindings>
struct JoinsAtMostOne;

template<class TFields, class TBindings>
struct BindingsDisjoint;

template<class TField, class... TBindings>
struct JoinsAtMostOne<TField, TypeList<TBindings...>> {
    static const std::size_t kJoined = CountOf<Contains<TField, typename TBindings::Members>::value...>::value;
    static const bool value = kJoined == 0u || kJoined == 1u;
};

template<class... TFields, class TBindings>
struct BindingsDisjoint<TypeList<TFields...>, TBindings> {
    static const bool value = AllOf<JoinsAtMostOne<TFields, TBindings>::value...>::value;
};

// The owner's bindings against its fields; an undeclared list conforms.
template<class TOwner, class TFields, class TBindings>
struct BindingsConformance;

template<class TOwner, class TFields, class... TBindings>
struct BindingsConformance<TOwner, TFields, TypeList<TBindings...>> {
    static const bool kOwnFields = AllOf<BindingConformance<TOwner, TBindings>::kOwnFields...>::value;
    static const bool kReferences = AllOf<BindingConformance<TOwner, TBindings>::kReferences...>::value;
    static const bool kPlainEdges = AllOf<BindingConformance<TOwner, TBindings>::kPlainEdges...>::value;
    static const bool kOneSpine = AllOf<BindingConformance<TOwner, TBindings>::kOneSpine...>::value;
    static const bool kDistinct = AllOf<BindingConformance<TOwner, TBindings>::kDistinct...>::value;
    static const bool kDisjoint = BindingsDisjoint<TFields, TypeList<TBindings...>>::value;
};

// The per-descriptor metadata over ONE field of an owner (columns and plain
// fields alike).
template<class TField>
struct FieldDeclarationMetadata {
    typedef typename MetadataOf<TField>::type AnnotationList;
    typedef DescriptionsConform<TField, typename AnnotationList::Annotations> Descriptions;
    static const bool kReferenceOnRefColumn = !DeclaresReference<TField>::value || FieldColumnIsReference<TField>::value;
    static const bool kDisplayNameAdmissible = !AnnotationList::kDisplayName || DisplayNameAdmissible<TField>::value;
    static const bool kDisplayName = AnnotationList::kDisplayName;
    static const NameUniqueness kNameUniqueness = AnnotationList::kNameUniqueness;
    static const std::size_t kOffset = ColumnOffsetOf<TField>::value;
};

// The declaration rules over a unit's fields, one bit a rule; a set bit is
// a rule every field keeps.
enum class FieldsRules : std::uint32_t {
    None = 0u,
    ReferenceOnRefColumn = 1u << 0,
    DisplayNameAdmissible = 1u << 1,
    DistinctOwners = 1u << 2,
    ForeignDeclared = 1u << 3,
    DirectionKnown = 1u << 4,
    Reference = 1u << 5,
    EdgeShape = 1u << 6,
    EndpointOwner = 1u << 7,
    ReverseAtKey = 1u << 8,
    TargetAgrees = 1u << 9,
    ScopesKnown = 1u << 10,
    Selects = 1u << 11,
    Sequences = 1u << 12,
    IndexSequence = 1u << 13,
    All = (1u << 14) - 1u,
};

constexpr FieldsRules operator|(FieldsRules a, FieldsRules b) {
    return static_cast<FieldsRules>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

constexpr FieldsRules operator&(FieldsRules a, FieldsRules b) {
    return static_cast<FieldsRules>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}

constexpr bool anyOf(FieldsRules rules, FieldsRules query) {
    return (static_cast<std::uint32_t>(rules) & static_cast<std::uint32_t>(query)) != 0u;
}

template<class TField>
constexpr FieldsRules fieldRules() {
    typedef FieldDeclarationMetadata<TField> Head;
    typedef typename Head::Descriptions Descriptions;
    return (Head::kReferenceOnRefColumn ? FieldsRules::ReferenceOnRefColumn : FieldsRules::None) |
           (Head::kDisplayNameAdmissible ? FieldsRules::DisplayNameAdmissible : FieldsRules::None) |
           (Descriptions::kDistinctOwners ? FieldsRules::DistinctOwners : FieldsRules::None) |
           (Descriptions::kForeignDeclared ? FieldsRules::ForeignDeclared : FieldsRules::None) |
           (Descriptions::kDirectionKnown ? FieldsRules::DirectionKnown : FieldsRules::None) |
           (Descriptions::kReference ? FieldsRules::Reference : FieldsRules::None) |
           (Descriptions::kEdgeShape ? FieldsRules::EdgeShape : FieldsRules::None) |
           (Descriptions::kEndpointOwner ? FieldsRules::EndpointOwner : FieldsRules::None) |
           (Descriptions::kReverseAtKey ? FieldsRules::ReverseAtKey : FieldsRules::None) |
           (Descriptions::kTargetAgrees ? FieldsRules::TargetAgrees : FieldsRules::None) |
           (Descriptions::kScopesKnown ? FieldsRules::ScopesKnown : FieldsRules::None) |
           (Descriptions::kSelects ? FieldsRules::Selects : FieldsRules::None) |
           (Descriptions::kSequences ? FieldsRules::Sequences : FieldsRules::None) |
           (Descriptions::kIndexSequence ? FieldsRules::IndexSequence : FieldsRules::None);
}

// Head / tail recursion, not a pack expansion over the metadata: the v140
// front end fails internally expanding a dependent nested member across a
// pack.
constexpr FieldsRules fieldsRulesOf(const TypeList<>*) {
    return FieldsRules::All;
}

template<class THead, class... TTail>
constexpr FieldsRules fieldsRulesOf(const TypeList<THead, TTail...>*) {
    return fieldRules<THead>() & fieldsRulesOf(static_cast<const TypeList<TTail...>*>(nullptr));
}

constexpr std::size_t numDisplayNamesOf(const TypeList<>*) {
    return 0u;
}

template<class THead, class... TTail>
constexpr std::size_t numDisplayNamesOf(const TypeList<THead, TTail...>*) {
    return (FieldDeclarationMetadata<THead>::kDisplayName ? 1u : 0u) +
           numDisplayNamesOf(static_cast<const TypeList<TTail...>*>(nullptr));
}

template<class TFieldList>
struct FieldsRulesOf {
    static const FieldsRules kRules = fieldsRulesOf(static_cast<const TFieldList*>(nullptr));
    static const std::size_t kNumDisplayNames = numDisplayNamesOf(static_cast<const TFieldList*>(nullptr));
    static_assert(anyOf(kRules, FieldsRules::ReferenceOnRefColumn),
                  "Reference belongs on a RefColumn descriptor - a data or key column has no reference tags");
    static_assert(anyOf(kRules, FieldsRules::DisplayNameAdmissible),
                  "DisplayName selects a keyed table's key-parallel Array<String> DataColumn");
    static_assert(kNumDisplayNames <= 1, "a table designates at most one DisplayName column");
    static_assert(anyOf(kRules, FieldsRules::DistinctOwners),
                  "a description relates two owners - same-table correlation is not expressible");
    static_assert(anyOf(kRules, FieldsRules::ForeignDeclared),
                  "a description's foreign endpoint is one of the foreign owner's declared Fields - a stray descriptor names "
                  "no delivered field");
    static_assert(anyOf(kRules, FieldsRules::DirectionKnown), "Via names a direction, Forward or Reverse");
    static_assert(anyOf(kRules, FieldsRules::Reference), "Via names a declared RefColumn - a plain field is no edge");
    static_assert(anyOf(kRules, FieldsRules::EdgeShape),
                  "a Via edge holds one id per entry - a PersistentId or a flat Array<PersistentId> following its owner's key "
                  "or anchor, never a nested list or a Pool");
    static_assert(anyOf(kRules, FieldsRules::EndpointOwner),
                  "a Forward Via edge is this owner's reference column, a Reverse Via edge the foreign owner's");
    static_assert(anyOf(kRules, FieldsRules::ReverseAtKey),
                  "a Reverse Via edge points at this owner's key - a keyless owner has none");
    static_assert(anyOf(kRules, FieldsRules::TargetAgrees), "the Via edge's Target domain names the other endpoint's owner");
    static_assert(anyOf(kRules, FieldsRules::ScopesKnown), "a description scope is WholeField or EntryValue");
    static_assert(anyOf(kRules, FieldsRules::Selects),
                  "EntryValue selects a key-parallel Array column's element at a table slot");
    static_assert(anyOf(kRules, FieldsRules::Sequences), "a description relates sequences - the selected operand is an Array");
    static_assert(anyOf(kRules, FieldsRules::IndexSequence),
                  "IndicesInto stores unsigned integers denoting elements of the foreign sequence");
};

// The DisplayName column's offset and declared policy.
template<class... TFields>
struct DisplayNameIn;

template<>
struct DisplayNameIn<> {
    static const bool kFound = false;
    static const std::size_t kOffset = 0;
    static const NameUniqueness kUniqueness = NameUniqueness::None;
    using Field = void;
};

template<class THead, class... TTail>
struct DisplayNameIn<THead, TTail...> {
    typedef DisplayNameIn<TTail...> Rest;
    typedef FieldDeclarationMetadata<THead> Head;
    static const bool kFound = Head::kDisplayName || Rest::kFound;
    static const std::size_t kOffset = Head::kDisplayName ? Head::kOffset : Rest::kOffset;
    static const NameUniqueness kUniqueness = Head::kDisplayName ? Head::kNameUniqueness : Rest::kUniqueness;
    using Field = typename std::conditional<Head::kDisplayName, THead, typename Rest::Field>::type;
};

template<class TList>
struct DisplayNameOf;

template<class... TFields>
struct DisplayNameOf<TypeList<TFields...>> : DisplayNameIn<TFields...> {};

}  // namespace impl

struct DeclaredReference {
    const char* field;
    FieldId fieldId;
    std::size_t offset;
    RefFlags flags;
    ObjectType targetObjectType;  // kNoTargetObjectType when undeclared
    bool flat;                    // Value is Array<PersistentId>: a per-entry readable id column
    bool ragged;                  // Value is Array<Array<PersistentId>>: an id column per outer element
    bool followsKey;              // the engine keeps this column parallel to the key, element i entry i's
    OwnershipScope ownershipScope;
    const DeclaredBinding* binding;
};

// One anchor-table entry: the column, its group's anchor (an anchor names
// itself; a matrix its rows anchor), the columns anchor of a matrix and the
// length ceiling of the list the group edits (the entry's inner list beside
// a key) for the byte-sizing preflight.
struct DeclaredAnchorColumn {
    std::size_t offset;
    std::size_t anchorOffset;
    std::size_t columnAnchorOffset;  // Matrix entries; 0 otherwise
    LengthType maxLength;
    bool matrix;
};

namespace impl {

template<class TOwner, bool HasKey, class... TColumns>
struct ReferenceFiller;

template<class TOwner, bool HasKey>
struct ReferenceFiller<TOwner, HasKey> {
    static std::size_t fill(DeclaredReference* /*out*/, std::size_t i) {
        return i;
    }
};

template<class TOwner, bool HasKey, class THead, class... TTail>
struct ReferenceFiller<TOwner, HasKey, THead, TTail...> {
    static std::size_t fill(DeclaredReference* out, std::size_t i) {
        if (IsRefColumn<THead>::value) {
            out[i].field = THead::Field::name();
            out[i].fieldId = fieldIdOf<typename THead::Field>();
            out[i].offset = THead::kOffset;
            out[i].flags = RefFlagsOf<THead>::value;
            out[i].targetObjectType = ObjectType{TargetObjectTypeOf<THead>::value};
            out[i].flat = std::is_same<typename std::remove_cv<typename THead::Field::Value>::type, Array<PersistentId>>::value;
            out[i].ragged =
                std::is_same<typename std::remove_cv<typename THead::Field::Value>::type, Array<Array<PersistentId>>>::value;
            out[i].followsKey = ColumnMetadata<TOwner, HasKey, THead>::kKeyParallel;
            out[i].ownershipScope = OwnershipScopeOf<THead>::value;
            out[i].binding = BindingRecordOf<typename BindingOfField<typename THead::Field>::type>::declared();
            ++i;
        }
        return ReferenceFiller<TOwner, HasKey, TTail...>::fill(out, i);
    }
};

// Anchors and dependents interleave as declared; group gathering is the
// reader's.
template<class TOwner, bool HasKey, class... TColumns>
struct AnchorColumnFiller;

template<class TOwner, bool HasKey>
struct AnchorColumnFiller<TOwner, HasKey> {
    static std::size_t fill(DeclaredAnchorColumn* /*out*/, std::size_t i) {
        return i;
    }
};

// Anchor members are array-valued by conformance; 0 (no length admitted)
// marks the impossible scalar case.
template<class V>
struct MaxArrayLengthOf {
    static const LengthType value = 0;
};

template<class U>
struct MaxArrayLengthOf<Array<U>> {
    static const LengthType value = maxArrayLength<U>();
};

template<class TOwner, bool HasKey, class THead, class... TTail>
struct AnchorColumnFiller<TOwner, HasKey, THead, TTail...> {
    static std::size_t fill(DeclaredAnchorColumn* out, std::size_t i) {
        typedef ColumnMetadata<TOwner, HasKey, THead> Structure;
        if (IsAnchorColumn<TOwner, HasKey, THead>::value) {
            out[i].offset = THead::kOffset;
            out[i].anchorOffset = Structure::kAnchor ? THead::kOffset : Structure::kAnchorOffset;
            out[i].columnAnchorOffset = Structure::kColumnAnchorOffset;
            out[i].maxLength = MaxArrayLengthOf<typename GroupListOf<typename THead::Field::Value, HasKey>::type>::value;
            out[i].matrix = Structure::kMatrix;
            ++i;
        }
        return AnchorColumnFiller<TOwner, HasKey, TTail...>::fill(out, i);
    }
};

template<class... TColumns>
struct OffsetFiller;

template<>
struct OffsetFiller<> {
    static std::size_t fill(std::size_t* /*out*/, std::size_t i) {
        return i;
    }
};

template<class THead, class... TTail>
struct OffsetFiller<THead, TTail...> {
    static std::size_t fill(std::size_t* out, std::size_t i) {
        out[i] = THead::kOffset;
        return OffsetFiller<TTail...>::fill(out, i + 1u);
    }
};

template<class TOwner, bool HasKey, class... TColumns>
struct PoolQuery;

template<class TOwner, bool HasKey>
struct PoolQuery<TOwner, HasKey> {
    static bool declares(std::size_t) {
        return false;
    }
};

template<class TOwner, bool HasKey, class THead, class... TTail>
struct PoolQuery<TOwner, HasKey, THead, TTail...> {
    static bool declares(std::size_t offset) {
        return (THead::kOffset == offset && ColumnMetadata<TOwner, HasKey, THead>::kPool) ||
               PoolQuery<TOwner, HasKey, TTail...>::declares(offset);
    }
};

}  // namespace impl

template<class TOwner, class TFields, class... TColumns>
struct Columns {
    using Unit = TOwner;
    typedef impl::ColumnPackInfo<TColumns...> Info;

    static_assert(impl::ColumnOffsetsUnique<TColumns...>::value,
                  "a member is declared by at most one column - a duplicate would join the derived tables once per "
                  "occurrence and be edited that many times");
    static_assert(Info::kNumKeys <= 1, "a table has at most one KeyColumn");
    static_assert(impl::AllOf<impl::TargetKeyedColumn<TColumns>::value...>::value,
                  "Target names a keyed table - a unit without a KeyColumn assigns no ids");

    static const bool kHasKey = Info::kNumKeys == 1;
    static const bool kErasesRecord = impl::CountOf<impl::IsScalarErasingColumn<TColumns>::value...>::value != 0;
    static const bool kErasedWithTarget = impl::CountOf<impl::IsScalarErasedWithTargetColumn<TColumns>::value...>::value != 0;

    static_assert(sizeof(impl::DispositionRulesOf<TOwner, kHasKey, TypeList<TColumns...>>) != 0,
                  "completing the reading class judges the disposition rules");
    typedef impl::BindingsConformance<TOwner, TFields, typename impl::BindingsOf<TOwner>::List> Bindings;
    static_assert(Bindings::kOwnFields,
                  "a binding's members are declared fields of its owner - a foreign field has no cell here");
    static_assert(Bindings::kReferences,
                  "a binding's members are RefColumns - a key, data or plain field has no reference cell to bind");
    static_assert(Bindings::kPlainEdges,
                  "a binding's members are plain edges, nulled together: an erasing role or ErasedWithTarget takes the entry "
                  "instead, and an AllowUnresolved or self-root cell is never nulled");
    static_assert(Bindings::kOneSpine,
                  "a binding's members follow one spine - all scalar PersistentId cells of the owner, or all flat "
                  "Array<PersistentId> columns of one key or one required anchor group - so every entry holds one cell of "
                  "each member");
    static_assert(Bindings::kDistinct, "a binding names each member once");
    static_assert(Bindings::kDisjoint,
                  "a field joins at most one binding - two bindings over one cell would disagree on a detach");
    static_assert(impl::CountOf<impl::IsScalarOwnerRefColumn<TColumns>::value...>::value <= 1,
                  "a record declares at most one scalar OwnerRef column - a second would make attribution depend on "
                  "declaration order");

    static_assert(sizeof(impl::FieldsRulesOf<TFields>) != 0, "completing the reading class judges the field declaration rules");

    typedef impl::DisplayNameOf<TFields> DisplayNameInfo;

    using KeyField = typename impl::KeyFieldOf<TColumns...>::type;

    static const bool kHasDisplayName = DisplayNameInfo::kFound;
    static const NameUniqueness kNameUniqueness = DisplayNameInfo::kUniqueness;
    static const std::size_t kKeyOffset = Info::kKeyOffset;
    static const std::size_t kDisplayNameOffset = DisplayNameInfo::kOffset;
    // Every declared column, the key among them; Parallel::kLength is the
    // columns parallel to the key alone.
    static const std::size_t kLength = sizeof...(TColumns);
    static const std::size_t kReferenceColumnsLength = Info::kNumRefs;
    static const std::size_t kAnchorColumnsLength = impl::NumAnchorColumns<TOwner, Info::kNumKeys == 1, TColumns...>::value;

    // Picked up by ParallelColumnsOf for keyed owners.
    typedef typename impl::GatherParallel<TOwner, kKeyOffset, impl::OffsetPack<>, TColumns...>::type Parallel;

    // Declaration order; an empty table returns a one-entry dummy the length
    // guards against reading (same for anchorColumns / classifies).
    static const DeclaredReference* referenceColumns() {
        struct Holder {
            DeclaredReference entries[kReferenceColumnsLength == 0 ? 1 : kReferenceColumnsLength];

            Holder() {
                entries[0].field = nullptr;
                entries[0].fieldId = nullptr;
                entries[0].offset = 0;
                entries[0].flags = RefFlags::None;
                entries[0].targetObjectType = kNoTargetObjectType;
                entries[0].flat = false;
                entries[0].ragged = false;
                entries[0].followsKey = false;
                entries[0].ownershipScope = OwnershipScope::None;
                entries[0].binding = nullptr;
                impl::ReferenceFiller<TOwner, kHasKey, TColumns...>::fill(entries, 0u);
            }
        };
        static const Holder holder;
        return holder.entries;
    }

    // The lookup every reference consumer resolves through; nullptr when
    // the member declares no reference.
    static const DeclaredReference* find(std::size_t memberOffset) {
        const DeclaredReference* refs = referenceColumns();
        for (std::size_t i = 0; i < kReferenceColumnsLength; ++i) {
            if (refs[i].offset == memberOffset) {
                return &refs[i];
            }
        }
        return nullptr;
    }

    static bool declaresReference(std::size_t memberOffset) {
        return find(memberOffset) != nullptr;
    }

    static bool declaresPool(std::size_t memberOffset) {
        return impl::PoolQuery<TOwner, kHasKey, TColumns...>::declares(memberOffset);
    }

    static const DeclaredAnchorColumn* anchorColumns() {
        struct Holder {
            DeclaredAnchorColumn entries[kAnchorColumnsLength == 0 ? 1 : kAnchorColumnsLength];

            Holder() {
                entries[0].offset = 0;
                entries[0].anchorOffset = 0;
                entries[0].columnAnchorOffset = 0;
                entries[0].maxLength = 0;
                entries[0].matrix = false;
                impl::AnchorColumnFiller<TOwner, kHasKey, TColumns...>::fill(entries, 0u);
            }
        };
        static const Holder holder;
        return holder.entries;
    }

    // The anchor column entry of the group `memberOffset` belongs to (a
    // matrix: its rows anchor), nullptr when it belongs to none; the lookup
    // the anchor propagation engine dispatches through.
    static const DeclaredAnchorColumn* findAnchor(std::size_t memberOffset) {
        const DeclaredAnchorColumn* axes = anchorColumns();
        for (std::size_t i = 0; i < kAnchorColumnsLength; ++i) {
            if (axes[i].offset == memberOffset) {
                return &axes[i];
            }
        }
        return nullptr;
    }

    // Any classification at all - the completeness sweep's question. A
    // DataColumn on a PersistentId member is the deliberate "not a
    // reference" opt-out; the Pool disposition the "not entry-parallel" one.
    static bool classifies(std::size_t memberOffset) {
        struct Holder {
            std::size_t offsets[kLength == 0 ? 1 : kLength];

            Holder() {
                offsets[0] = 0;
                impl::OffsetFiller<TColumns...>::fill(offsets, 0u);
            }
        };
        static const Holder holder;
        for (std::size_t i = 0; i < kLength; ++i) {
            if (holder.offsets[i] == memberOffset) {
                return true;
            }
        }
        return false;
    }
};

template<class TOwner, class TFields, class... TColumns>
const bool Columns<TOwner, TFields, TColumns...>::kHasKey;
template<class TOwner, class TFields, class... TColumns>
const bool Columns<TOwner, TFields, TColumns...>::kErasesRecord;
template<class TOwner, class TFields, class... TColumns>
const bool Columns<TOwner, TFields, TColumns...>::kErasedWithTarget;
template<class TOwner, class TFields, class... TColumns>
const bool Columns<TOwner, TFields, TColumns...>::kHasDisplayName;
template<class TOwner, class TFields, class... TColumns>
const NameUniqueness Columns<TOwner, TFields, TColumns...>::kNameUniqueness;
template<class TOwner, class TFields, class... TColumns>
const std::size_t Columns<TOwner, TFields, TColumns...>::kKeyOffset;
template<class TOwner, class TFields, class... TColumns>
const std::size_t Columns<TOwner, TFields, TColumns...>::kDisplayNameOffset;
template<class TOwner, class TFields, class... TColumns>
const std::size_t Columns<TOwner, TFields, TColumns...>::kLength;
template<class TOwner, class TFields, class... TColumns>
const std::size_t Columns<TOwner, TFields, TColumns...>::kReferenceColumnsLength;
template<class TOwner, class TFields, class... TColumns>
const std::size_t Columns<TOwner, TFields, TColumns...>::kAnchorColumnsLength;

namespace impl {

template<class TAccum, class TList>
struct DeclaredColumnsIn;

template<class TAccum, class THead, class TTail, bool Declares>
struct AppendIfColumn;

template<class... TAcc>
struct DeclaredColumnsIn<TypeList<TAcc...>, TypeList<>> {
    using type = TypeList<TAcc...>;
};

template<class TAccum, class THead, class... TTail>
struct DeclaredColumnsIn<TAccum, TypeList<THead, TTail...>> {
    using type = typename AppendIfColumn<TAccum, THead, TypeList<TTail...>, DeclaresColumn<THead>::value>::type;
};

template<class... TAcc, class THead, class TTail>
struct AppendIfColumn<TypeList<TAcc...>, THead, TTail, true> {
    static_assert(std::is_same<typename THead::Column::Field, THead>::value,
                  "a descriptor's Column wraps the descriptor itself - a column over another descriptor would join this "
                  "owner's tables with that member's offset and column structure");
    using type = typename DeclaredColumnsIn<TypeList<TAcc..., typename THead::Column>, TTail>::type;
};

template<class TAccum, class THead, class TTail>
struct AppendIfColumn<TAccum, THead, TTail, false> {
    using type = typename DeclaredColumnsIn<TAccum, TTail>::type;
};

template<class TOwner, bool Described>
struct DerivedFieldListOf {
    using type = TypeList<>;
};

template<class TOwner>
struct DerivedFieldListOf<TOwner, true> {
    using type = typename Reflect<TOwner>::Fields::List;
};

template<class TOwner, class TFields, class TColumnList>
struct ColumnsFromList;

template<class TOwner, class TFields, class... TColumns>
struct ColumnsFromList<TOwner, TFields, TypeList<TColumns...>> : Columns<TOwner, TFields, TColumns...> {};

template<class TOwner, class TFields>
struct ColumnsFromFields : ColumnsFromList<TOwner, TFields, typename DeclaredColumnsIn<TypeList<>, TFields>::type> {};

}  // namespace impl

// The owner's tables, derived from its field descriptors. An owner
// declaring no columns (plain records, undescribed types) yields the empty
// table, so consumers need no presence detection. Units and records
// (structs reached through an Array member) declare through the SAME
// surface; a record is an owner with no KeyColumn.
template<class TOwner>
struct ColumnsOf
    : impl::ColumnsFromFields<TOwner, typename impl::DerivedFieldListOf<TOwner, impl::HasDescribedFields<TOwner>::value>::type> {
};

template<class TUnit>
struct IsKeyedTable {
    static const bool value = ColumnsOf<TUnit>::kHasKey;
};

template<class TUnit>
const bool IsKeyedTable<TUnit>::value;

namespace impl {

// Keyed owners derive the engine trait; the rest get an EMPTY base so
// ParallelColumnsOf stays instantiable for undeclared units.
template<class TUnit, bool Keyed>
struct ParallelFromColumns {};

template<class TUnit>
struct ParallelFromColumns<TUnit, true> : ColumnsOf<TUnit>::Parallel {};

}  // namespace impl

// Derived from ColumnsOf exclusively; direct specialization is not an
// extension point.
template<class TUnit>
struct ParallelColumnsOf : impl::ParallelFromColumns<TUnit, IsKeyedTable<TUnit>::value> {};

}  // namespace n2io
