// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Columns.h"
#include "n2io/Flags.h"
#include "n2io/Image.h"
#include "n2io/Macros.h"
#include "n2io/Manifest.h"
#include "n2io/TypeDefs.h"
#include "n2io/TypeList.h"
#include "n2io/Types.h"
#include "n2io/UnitMetadata.h"
#include "n2io/Utils.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// Dependency relations. `forEachDependentRange(first, last, visit)`, given
// dependency targets at first..last, calls `visit(a, b)` once per range
// a..b, both ends inclusive, of the ids at which a unit declaring the
// relation depends on one of them. A range open upward ends at
// kLastUnitId; a relation with gaps visits once per range, a <= b, in any
// order. Custom relations supply the same static signature. The ids a call
// is given come from attacker-controlled Index entries: how many ranges it
// visits is a property of the relation, never of those ids.
//
// A relation's ranges must settle, as the built-in ones do under any
// schema - they visit only ends they were given, 0 and kLastUnitId: with N
// the schema's units and one more for those it does not declare, the
// shortest chain of edges from a unit to one it depends on stays under
// 4 x N x N edges. A relation that visits further ids round after round -
// the dependent at K targeting K - 1 the axis along - breaks it.

// The dependent at K targets K.
struct Same {
    template<class F>
    static void forEachDependentRange(UnitId first, UnitId last, F& visit) {
        visit(first, last);
    }
};

// The dependent at any K targets id 0: of a Singleton-distributed target its
// sole instance, of a Partitioned one its unit at id 0.
struct Singular {
    template<class F>
    static void forEachDependentRange(UnitId first, UnitId /*last*/, F& visit) {
        if (first == 0u) {
            visit(UnitId{0u}, kLastUnitId);
        }
    }
};

// What a selection names: units - by type, by key, by partition - or unit
// ids, every Partitioned unit kept at the ids selected and every Singleton
// beside them. Its closure keeps what it names and, round after round over
// the schema's DependsOn edges until a round adds none, the ids those kept
// depend on: of a Singleton target id 0 alone, and through a Plural edge
// none under UnitIds. A selection of unit ids closed under Units keeps a
// Singleton's Plural targets at every id: units beyond need, never one
// dropped.
enum class Selection : std::uint8_t {
    Units,
    UnitIds
};

// Edges of a Singleton-distributed unit onto a Partitioned one: every unit
// of the target, at any id.
struct Plural {
    template<class F>
    static void forEachDependentRange(UnitId /*first*/, UnitId /*last*/, F& visit) {
        visit(UnitId{0u}, UnitId{0u});
    }
};

// Unit distributions: how a unit type's data spreads across unit ids.

// One unit per unit id - the table content split along the id axis.
struct Partitioned {};

// Exactly one unit, pinned at id 0 - no id axis. The UnitLayout gate
// rejects any other id; id-selection filters keep singletons
// unconditionally (they describe the whole set, not one id of it).
// Edges onto singletons use the Singular relation, a singleton's own onto
// a Partitioned unit the Plural one.
struct Singleton {};

// How views read a KEPT declaration - one a higher UnitVersion of its
// UnitType follows in the schema - stated in its UnitDef beside the
// distribution. ImageSchema refuses a kept declaration stating neither;
// the latest of a type states none, or one ahead of a successor an
// ExtendedSchema declares. The statement is the schema's consumer's to
// honour - its typed views and its load verdict; n2io's own handles read
// every declared version.

// Views read a unit stored at this declaration where it lies.
struct Readable {};

// A unit stored at this declaration is read only once an explicit convert
// has brought it to a later one.
struct NeedsConvert {};

// The unit type's units carry flags::Derived.
struct Derived {};

namespace impl {

// A UnitDef's trailing arguments, each known by its type: one reading at
// most, Required and Derived once at most each, in any order.
template<class... TTags>
struct UnitTags {
    using Reading = void;
    static const unsigned kReadings = 0u;
    static const unsigned kRequireds = 0u;
    static const unsigned kDeriveds = 0u;
};

template<class THead, class... TTail>
struct UnitTags<THead, TTail...> {
    static const bool kIsReading = std::is_same<THead, Readable>::value || std::is_same<THead, NeedsConvert>::value;
    static const bool kIsRequired = std::is_same<THead, Required>::value;
    static const bool kIsDerived = std::is_same<THead, Derived>::value;
    static_assert(kIsReading || kIsRequired || kIsDerived,
                  "a UnitDef's trailing arguments are n2io::Readable, n2io::NeedsConvert, n2io::Required and n2io::Derived");

    using Reading = typename std::conditional<kIsReading, THead, typename UnitTags<TTail...>::Reading>::type;
    static const unsigned kReadings = (kIsReading ? 1u : 0u) + UnitTags<TTail...>::kReadings;
    static const unsigned kRequireds = (kIsRequired ? 1u : 0u) + UnitTags<TTail...>::kRequireds;
    static const unsigned kDeriveds = (kIsDerived ? 1u : 0u) + UnitTags<TTail...>::kDeriveds;
};

}  // namespace impl

// Compile-time schema entry: a UnitType with its (unit, file) version pair.
// Schema unit structs inherit from it for dispatch. TDistribution is stated
// explicitly - a silent default would rot; the reading is absent until a
// later declaration of the type makes this one kept. Distinct from
// n2io::Unit, the runtime handle to an Index entry.
template<UnitType Type, VersionType UnitVersion, VersionType FileVersion, class TDistribution, class... TTags>
struct UnitDef {
    static_assert(impl::UnitTags<TTags...>::kReadings <= 1u, "a UnitDef states one reading at most");
    static_assert(impl::UnitTags<TTags...>::kRequireds <= 1u, "a UnitDef states Required once at most");
    // HasOneDistributionPerUnitType compares Singleton verdicts: with no third
    // distribution, the versions of a type also state Partitioned alike.
    static_assert(std::is_same<TDistribution, Partitioned>::value || std::is_same<TDistribution, Singleton>::value,
                  "a UnitDef's distribution is n2io::Partitioned or n2io::Singleton");

    using Distribution = TDistribution;
    using Reading = typename impl::UnitTags<TTags...>::Reading;
    // Every image of the schema holds the units of a Required type through
    // any filter: the schema's consumer keeps them in its loads and saves
    // and never drops them in an evict. Its n2io readers: isRequiredUnit, which
    // StreamingImage::init, validation::detectImageMetadata and the byte-order
    // swap's eviction ask; the HasRequiredUnitsFirst and
    // HasOneRequiredPerUnitType traits; and the schema walk's unitMetadataOf,
    // whose flags::Required every entry of the type carries.
    static const bool kRequired = impl::UnitTags<TTags...>::kRequireds != 0u;
    static const bool kDerived = impl::UnitTags<TTags...>::kDeriveds != 0u;
    static_assert(impl::UnitTags<TTags...>::kDeriveds <= 1u, "a UnitDef states Derived once at most");
    static_assert(!(kDerived && kRequired), "a UnitDef states Derived or Required, never both: a Derived unit may be evicted");

    // Report vocabulary (diagnostics, introspection); schema units SHADOW
    // this with their own label. nullptr = unlabeled.
    static constexpr const char* unitLabel() {
        return nullptr;
    }

    static constexpr UnitType type() {
        return Type;
    }

    static constexpr VersionType version() {
        return UnitVersion;
    }

    static constexpr VersionType fileVersion() {
        return FileVersion;
    }
};

template<UnitType Type, VersionType UnitVersion, VersionType FileVersion, class TDistribution, class... TTags>
const bool UnitDef<Type, UnitVersion, FileVersion, TDistribution, TTags...>::kRequired;

template<UnitType Type, VersionType UnitVersion, VersionType FileVersion, class TDistribution, class... TTags>
const bool UnitDef<Type, UnitVersion, FileVersion, TDistribution, TTags...>::kDerived;

// Schema-author trait converting a unit between UnitVersion layouts.
// Specialize per (src, dst) pair - each direction separately - overriding
// `exists()` to true and implementing `convert`. Conversion runs inside
// one mutable image (both image params point at it): src bytes still
// live at `srcOff`, the dst entry is freshly allocated at `dstOff` with its
// self-relative offsets sentinel-initialised; the orchestrator evicts src
// afterwards. Returning false aborts the conversion and leaves the image
// in an unspecified mid-conversion state. A converter may also state
// `static constexpr bool convertsInPlace()`: true where the destination
// declaration reads the source unit's bytes as they lie and nothing is
// left to judge - the conversion may then convert the units where they
// lie: no byte of a unit moves, the entry takes the destination version.
template<class TSrcUnit, class TDstUnit>
struct UnitConverter {
    static constexpr bool exists() {
        return false;
    }

    static bool convert(Image* /*srcImg*/, AbsOffType /*srcOff*/, Image* /*dstImg*/, AbsOffType /*dstOff*/) {
        return false;
    }
};

namespace impl {

template<class TUnit>
struct HasSingletonUnit {
    static const bool value = std::is_same<typename TUnit::Distribution, Singleton>::value;
};

template<class TUnit>
struct HasRequiredUnit {
    static const bool value = TUnit::kRequired;
};

template<class TUnit>
struct HasDerivedUnit {
    static const bool value = TUnit::kDerived;
};

template<class TUnit>
struct HasStatedReading {
    static const bool value = !std::is_void<typename TUnit::Reading>::value;
};

constexpr std::size_t midpoint(std::size_t lo, std::size_t hi) {
    return lo + (hi - lo) / 2u;
}

}  // namespace impl

// Compile-time bisection over a TypeList of UnitDefs in ascending
// (UnitType, VersionType) order. The dispatch IS the tree: ceil(log2 N)
// runtime comparisons, no materialized table. TQuery's key is (type,
// version), compared with the version `TQuery::versionOf<M>()` reads of
// unit M, which orders a type's declarations as their unit versions do.
// `at<M>(args...)` returns the result at M; `boundAt<TList, I>()` the
// result at the empty range [I, I): every unit before I sorts before the
// key, every unit from I after.

template<class TList, std::size_t Lo, std::size_t Hi>
struct BisectDispatch {
    template<class TQuery, typename... Args>
    static typename TQuery::Result find(const TQuery& query, Args&&... args) {
        static constexpr std::size_t Mid = impl::midpoint(Lo, Hi);
        using M = typename impl::At<TList, Mid>::type;
        const VersionType version = TQuery::N2IO_TEMPLATE_KEYWORD versionOf<M>();
        if (M::type() < query.type || (M::type() == query.type && version < query.version)) {
            return BisectDispatch<TList, Mid + 1, Hi>::find(query, std::forward<Args>(args)...);
        }
        if (query.type < M::type() || (query.type == M::type() && query.version < version)) {
            return BisectDispatch<TList, Lo, Mid>::find(query, std::forward<Args>(args)...);
        }
        return query.N2IO_TEMPLATE_KEYWORD at<M>(std::forward<Args>(args)...);
    }
};

template<class TList, std::size_t I>
struct BisectDispatch<TList, I, I> {
    template<class TQuery, typename... Args>
    static typename TQuery::Result find(const TQuery& query, Args&&... /*args*/) {
        return query.N2IO_TEMPLATE_KEYWORD boundAt<TList, I>();
    }
};

namespace impl {

// forUnit's query: the unit declared at (type, version), dispatched to.
template<class TCallback>
struct DeclarationQuery {
    using Result = bool;

    UnitType type;
    VersionType version;
    TCallback* callback;

    template<class TUnit>
    static constexpr VersionType versionOf() {
        return TUnit::version();
    }

    template<class TUnit, typename... Args>
    bool at(Args&&... args) const {
        callback->N2IO_TEMPLATE_KEYWORD operator()<TUnit>(std::forward<Args>(args)...);
        return true;
    }

    template<class TList, std::size_t I>
    bool boundAt() const {
        return false;
    }
};

}  // namespace impl

// Schema-integrity traits, declared ahead of ImageSchema's auto-asserts.

template<class TSchemaOrList>
struct HasUniqueUnits;

template<class TSchemaOrList>
struct HasAcyclicDependencies;

template<class TSchemaOrList>
struct HasBidirectionalConverters;

template<class TSchemaOrList>
struct HasSortedUnits;

template<class TSchemaOrList>
struct HasSortedFileVersions;

template<class TSchemaOrList>
struct HasNoNestedSlotMaps;

template<class TSchemaOrList>
struct HasNoNestedUnits;

template<class TSchemaOrList>
struct HasServableNativeArrays;

template<class TSchemaOrList>
struct HasStatedKeptUnits;

template<class TSchemaOrList>
struct HasOneDistributionPerUnitType;

template<class TSchemaOrList>
struct HasOneRequiredPerUnitType;

template<class TSchemaOrList>
struct HasNoKeyedDerivedUnits;

template<class TSchemaOrList>
struct HasNoDependenciesOnDerived;

// No default relation: every edge states how its target id derives.
template<class TUnit, class TRelation>
struct Dependency {
    using Unit = TUnit;
    using Relation = TRelation;
};

template<class... Deps>
struct DependencyList {};

namespace walk {

// Defined in the internal tier (n2io/SchemaFingerprint.h, n2io/SchemaWalk.h):
// a schema's fingerprint() names them so that a call compiles only where
// their definitions are seen.
class SchemaFingerprint;

template<class TVisitor>
struct SchemaUnitDispatcher;

// Which facts of the walk a SchemaFingerprint writes. Declaration: the whole
// stream it writes. UnitLayout: a fact is in where a build that differs in it
// reads a unit's stored bytes at another place or to another meaning, and
// out where it changes only what validation, a remove or a remap does.
//   in   the unit's type, version, declared bits, size and alignment; the
//        object type a table assigns; each field's name, leaf type,
//        encoding, offset, size, leaf size, leaf alignment, semantic (one
//        stored id read as the entry's own identity, a reference or a
//        plain value), disposition and anchor names (an array read per
//        entry, as one group's or as a pool; a matrix's cells by rows or
//        transposed); an enum's byte width and every enumerator's name and
//        value; the array and target frames. A field's, an anchor's and an
//        enumerator's name is identity, not a label: two columns alike in
//        shape exchanged, or two enumerators' names exchanged over their
//        values, read the same bytes to another meaning and differ from two
//        renames in nothing else, so a rename of any of them changes the
//        value, as the declaration rule demands a step for it.
//   out  the unit, table and enum names; the file version a unit enters
//        at; the dependency edges; a field's reference tags, target object
//        type, required, ownership scope, binding, display name, name
//        uniqueness and descriptions; and, as under Declaration, the
//        unit's schema status: it says how a kept declaration is read,
//        never what it lays out, so the declaration a step keeps states
//        its reading tag and keeps both of its values.
// Units still sum, so one (type, version) declaration's value is a sink fed
// that unit alone, and a sink fed several units in turn holds the sum of
// their values.
// HELD IN BYTES THAT MUST STAY READABLE: from the first package that holds
// a UnitLayout value, what UnitLayout writes and its hash do not move
// unless the holder's own layout number steps.
enum class FingerprintScope : std::uint8_t {
    Declaration,
    UnitLayout,
};

template<class TUnit>
inline UnitMetadata unitMetadataOf() {
    UnitMetadata metadata;
    metadata.type = TUnit::type();
    metadata.version = TUnit::version();
    metadata.fileVersion = TUnit::fileVersion();
    metadata.unitLabel = TUnit::unitLabel();
    metadata.size = static_cast<std::uint32_t>(sizeof(TUnit));
    metadata.alignment = static_cast<std::uint32_t>(alignof(TUnit));
    metadata.flags = (std::is_same<typename TUnit::Distribution, Partitioned>::value ? flags::Partitioned : flags::None) |
                     (TUnit::kRequired ? flags::Required : flags::None) | (TUnit::kDerived ? flags::Derived : flags::None);
    metadata.schemaStatus = std::is_same<typename TUnit::Reading, Readable>::value       ? SchemaStatus::Readable
                            : std::is_same<typename TUnit::Reading, NeedsConvert>::value ? SchemaStatus::NeedsConvert
                                                                                         : SchemaStatus::Unstated;
    return metadata;
}

}  // namespace walk

// Algorithm selector for `forUnit` over a pack in any order: Linear is an
// O(N) scan; Binary is an O(log N) bisection of impl::SortedUnitsOf.
enum class LookupType : std::uint8_t {
    Linear = 0,
    Binary = 1,
};

namespace impl {

// Whether T's definition is seen here; read only where a type left
// incomplete is refused, so no answer is ever taken both ways.
template<class T, class = void>
struct IsComplete : std::false_type {};

template<class T>
struct IsComplete<T, decltype(void(sizeof(T)))> : std::true_type {};

// A whole-pack judgement is a constexpr scan over the pack's coordinates
// laid out as arrays, read by index: one function instantiation per pack.
// A pair scan walks p = i * width + j. One trailing pad cell keeps an empty
// pack's arrays non-empty.
template<std::size_t N>
struct UnitCoords {
    UnitType types[N + 1u];
    VersionType versions[N + 1u];
    VersionType fileVersions[N + 1u];
};

template<class... TUnits>
constexpr UnitCoords<sizeof...(TUnits)> unitCoordsOf() {
    return UnitCoords<sizeof...(TUnits)>{{TUnits::type()..., 0u}, {TUnits::version()..., 0u}, {TUnits::fileVersion()..., 0u}};
}

// Whether TPredicate::at(p, context...) holds at any position p of [lo, hi).
// A C++11 constexpr function is one expression and cannot loop, so every
// scan here recurses, and by halves: its depth is logarithmic in the range.
template<class TPredicate, class... TContext>
constexpr bool anyPosition(std::size_t lo, std::size_t hi, const TContext&... context) {
    return hi - lo < 2u ? (lo < hi && TPredicate::at(lo, context...))
                        : (anyPosition<TPredicate>(lo, midpoint(lo, hi), context...) ||
                           anyPosition<TPredicate>(midpoint(lo, hi), hi, context...));
}

// The position of [lo, hi) TCandidate answers, `none` when there is none:
// at(p, none, context...) answers p or `none`; of(l, r, none, context...)
// which of two halves' answers stands. anyPosition is not a positionOf:
// its `||` stops at the first true and joins without a call, where an `of`
// call at every join costs MSVC memory.
template<class TCandidate, class... TContext>
constexpr std::size_t positionOf(std::size_t none, std::size_t lo, std::size_t hi, const TContext&... context) {
    return hi - lo < 2u ? (lo < hi ? TCandidate::at(lo, none, context...) : none)
                        : TCandidate::of(positionOf<TCandidate>(none, lo, midpoint(lo, hi), context...),
                                         positionOf<TCandidate>(none, midpoint(lo, hi), hi, context...),
                                         none,
                                         context...);
}

// Whether position a's (UnitType, VersionType) lies strictly below position b's.
template<std::size_t N>
constexpr bool coordBefore(const UnitCoords<N>& units, std::size_t a, std::size_t b) {
    return units.types[a] < units.types[b] || (units.types[a] == units.types[b] && units.versions[a] < units.versions[b]);
}

// Whether position a sorts before position b in (UnitType, VersionType)
// order, the earlier position first of two at one coordinate: a pack that
// SortedUnitsOf refuses still sorts to a permutation, so its refusal is
// the one error.
template<std::size_t N>
constexpr bool sortsBefore(const UnitCoords<N>& units, std::size_t a, std::size_t b) {
    return a < b ? !coordBefore(units, b, a) : coordBefore(units, a, b);
}

// The first position sorting after `previous` (every position when
// `previous` is none).
struct NextInOrder {
    template<std::size_t N>
    static constexpr std::size_t at(std::size_t p, std::size_t none, const UnitCoords<N>& units, std::size_t previous) {
        return (previous == none || sortsBefore(units, previous, p)) ? p : none;
    }

    template<std::size_t N>
    static constexpr std::size_t of(std::size_t l,
                                    std::size_t r,
                                    std::size_t none,
                                    const UnitCoords<N>& units,
                                    std::size_t /*previous*/) {
        return l == none ? r : (r == none || sortsBefore(units, l, r)) ? l : r;
    }
};

// The position of TList's k-th unit in (UnitType, VersionType) order.
template<class TList, std::size_t K>
struct SortedPositionAt;

template<class... TUnits>
struct SortedPositionAt<TypeList<TUnits...>, 0u> {
    static constexpr std::size_t value =
        positionOf<NextInOrder>(sizeof...(TUnits), 0u, sizeof...(TUnits), unitCoordsOf<TUnits...>(), sizeof...(TUnits));
};

template<class... TUnits, std::size_t K>
struct SortedPositionAt<TypeList<TUnits...>, K> {
    static constexpr std::size_t value = positionOf<NextInOrder>(sizeof...(TUnits),
                                                                 0u,
                                                                 sizeof...(TUnits),
                                                                 unitCoordsOf<TUnits...>(),
                                                                 SortedPositionAt<TypeList<TUnits...>, K - 1u>::value);
};

template<class TList, class TSeq>
struct SortedUnitsImpl;

template<class TList, std::size_t... Ks>
struct SortedUnitsImpl<TList, IndexSequence<Ks...>> {
    using type = TypeList<typename At<TList, SortedPositionAt<TList, Ks>::value>::type...>;
};

// TList in the order BisectDispatch bisects, sorted at compile time where
// it is not already: no ImageSchema trait asserts its pack sorted. A pack
// it sorts is refused two units at one coordinate, of which a bisection and
// a scan would reach different ones.
template<class TList, bool = HasSortedUnits<TList>::value>
struct SortedUnitsOf;

template<class... TUnits>
struct SortedUnitsOf<TypeList<TUnits...>, true> {
    using type = TypeList<TUnits...>;
};

template<class... TUnits>
struct SortedUnitsOf<TypeList<TUnits...>, false> {
    static_assert(HasUniqueUnits<TypeList<TUnits...>>::value,
                  "a unit pack n2io bisects holds one (UnitType, UnitVersion) coordinate each: of two units at one "
                  "coordinate a bisection would reach either");
    using type = typename SortedUnitsImpl<TypeList<TUnits...>, typename MakeIndexSequence<sizeof...(TUnits)>::type>::type;
};

template<std::size_t N>
struct Verdicts {
    bool values[N + 1u];

    constexpr bool at(std::size_t i) const {
        return values[i];
    }
};

template<class TVerdicts>
constexpr std::size_t countTrue(const TVerdicts& verdicts, std::size_t lo, std::size_t hi) {
    return hi - lo < 2u ? ((lo < hi && verdicts.at(lo)) ? 1u : 0u)
                        : countTrue(verdicts, lo, midpoint(lo, hi)) + countTrue(verdicts, midpoint(lo, hi), hi);
}

// The index of the k-th true verdict in [lo, hi); hi where [lo, hi) holds
// no more than k.
template<class TVerdicts>
constexpr std::size_t nthTrue(const TVerdicts& verdicts, std::size_t k, std::size_t lo, std::size_t hi) {
    return hi - lo < 2u ? ((lo < hi && k == 0u && verdicts.at(lo)) ? lo : hi)
           : k < countTrue(verdicts, lo, midpoint(lo, hi))
               ? nthTrue(verdicts, k, lo, midpoint(lo, hi))
               : nthTrue(verdicts, k - countTrue(verdicts, lo, midpoint(lo, hi)), midpoint(lo, hi), hi);
}

// TAt<TList, p> for every true verdict p of TKeep::verdicts() (kLength
// cells), in verdict order. Every verdict scan is evaluated into a static
// member and the member named as the template argument: a constexpr call
// on a class-type temporary inside a template argument list is refused by
// MSVC v140.
template<class TKeep, std::size_t K>
struct NthTrueOf {
    static constexpr std::size_t value = nthTrue(TKeep::verdicts(), K, 0u, TKeep::kLength);
};

template<class TKeep>
struct TrueCountOf {
    static constexpr std::size_t value = countTrue(TKeep::verdicts(), 0u, TKeep::kLength);
};

template<class TList, class TKeep, template<class, std::size_t> class TAt, class TSeq>
struct SelectedImpl;

template<class TList, class TKeep, template<class, std::size_t> class TAt, std::size_t... Ks>
struct SelectedImpl<TList, TKeep, TAt, IndexSequence<Ks...>> {
    using type = TypeList<typename TAt<TList, NthTrueOf<TKeep, Ks>::value>::type...>;
};

template<class TList, class TKeep, template<class, std::size_t> class TAt>
struct Selected {
    using type = typename SelectedImpl<TList, TKeep, TAt, typename MakeIndexSequence<TrueCountOf<TKeep>::value>::type>::type;
};

struct DeclaredCoord {
    template<std::size_t N, std::size_t M>
    static constexpr bool at(std::size_t p, const UnitCoords<N>& units, const UnitCoords<M>& pool, std::size_t width) {
        return units.types[p / width] == pool.types[p % width] && units.versions[p / width] == pool.versions[p % width];
    }
};

// The first position whose coordinate is (type, version).
struct FirstCoord {
    template<std::size_t N>
    static constexpr std::size_t at(std::size_t p,
                                    std::size_t none,
                                    const UnitCoords<N>& units,
                                    UnitType type,
                                    VersionType version) {
        return (units.types[p] == type && units.versions[p] == version) ? p : none;
    }

    template<std::size_t N>
    static constexpr std::size_t of(std::size_t l,
                                    std::size_t r,
                                    std::size_t none,
                                    const UnitCoords<N>& /*units*/,
                                    UnitType /*type*/,
                                    VersionType /*version*/) {
        return l != none ? l : r;
    }
};

// Whether unit i's (UnitType, UnitVersion) coordinate is one the pool declares.
template<std::size_t N, std::size_t M>
constexpr bool coordDeclared(const UnitCoords<N>& units, const UnitCoords<M>& pool, std::size_t width, std::size_t i) {
    return anyPosition<DeclaredCoord>(i * width, (i + 1u) * width, units, pool, width);
}

template<class TFullList, class TBaseList, class TSeq>
struct DeltaKeep;

template<class... TFullUnits, class... TBaseUnits, std::size_t... Is>
struct DeltaKeep<TypeList<TFullUnits...>, TypeList<TBaseUnits...>, IndexSequence<Is...>> {
    static constexpr std::size_t kLength = sizeof...(TFullUnits);

    static constexpr Verdicts<kLength> verdicts() {
        return Verdicts<kLength>{
            {!coordDeclared(unitCoordsOf<TFullUnits...>(), unitCoordsOf<TBaseUnits...>(), sizeof...(TBaseUnits), Is)..., false}};
    }
};

// TFullUnits minus the coordinates TBaseList declares, order kept.
template<class TFullList, class TBaseList>
struct DeltaUnitsOf;

template<class... TFullUnits, class TBaseList>
struct DeltaUnitsOf<TypeList<TFullUnits...>, TBaseList> {
    using type =
        typename Selected<TypeList<TFullUnits...>,
                          DeltaKeep<TypeList<TFullUnits...>, TBaseList, typename MakeIndexSequence<sizeof...(TFullUnits)>::type>,
                          At>::type;
};

// Dispatch over a unit pack. `forEachUnit` visits the pack in order;
// `forUnit` dispatches the (type, version) match to
// `callback.template operator()<TUnit>(args...)` and returns whether it
// dispatched, so a miss is detectable without trip-flags. Linear is one
// body per pack and callback (no per-level symbols); `dispatched`
// short-circuits the expansion after the unique match. An empty pack
// degenerates the expanders to `int[]{0}` - a no-op.
template<class TList>
struct UnitPackDispatch;

template<class... TUnits>
struct UnitPackDispatch<TypeList<TUnits...>> {
    template<class TCallback>
    static void forEachUnit(TCallback& callback) {
        using expander = int[];
        (void)expander{0, (callback.N2IO_TEMPLATE_KEYWORD operator()<TUnits>(), 0)...};
        N2IO_UNUSED(callback);
    }

    template<class TFingerprint>
    static HashType fingerprint() {
        static_assert(IsComplete<TFingerprint>::value,
                      "a schema's fingerprint() is the schema walk hashed, which the internal tier defines: include "
                      "n2io/SchemaFingerprint.h where fingerprint() is called");
        TFingerprint sink;
        walk::SchemaUnitDispatcher<TFingerprint> dispatch{&sink};
        forEachUnit(dispatch);
        return sink.value();
    }

    template<LookupType LT, class TCallback, typename... Args>
    static bool forUnit(UnitType type, VersionType version, TCallback& callback, Args&&... args) {
        return forUnitImpl(std::integral_constant<LookupType, LT>{}, type, version, callback, std::forward<Args>(args)...);
    }

private:
    template<class TCallback, typename... Args>
    static bool forUnitImpl(std::integral_constant<LookupType, LookupType::Linear>,
                            UnitType type,
                            VersionType version,
                            TCallback& callback,
                            Args&&... args) {
        bool dispatched = false;
        using expander = int[];
        (void)expander{0,
                       (dispatched = dispatched || tryUnit<TUnits>(type, version, callback, std::forward<Args>(args)...), 0)...};
        // On an empty pack these would read as set-but-unused.
        N2IO_UNUSED(type);
        N2IO_UNUSED(version);
        N2IO_UNUSED(callback);
        (void)expander{0, (N2IO_UNUSED(args), 0)...};
        return dispatched;
    }

    // Whether TCandidate is the (type, version) asked for; the callback ran when it is.
    template<class TCandidate, class TCallback, typename... Args>
    static bool tryUnit(UnitType type, VersionType version, TCallback& callback, Args&&... args) {
        if (TCandidate::type() != type || TCandidate::version() != version) {
            return false;
        }
        callback.N2IO_TEMPLATE_KEYWORD operator()<TCandidate>(std::forward<Args>(args)...);
        return true;
    }

    template<class TCallback, typename... Args>
    static bool forUnitImpl(std::integral_constant<LookupType, LookupType::Binary>,
                            UnitType type,
                            VersionType version,
                            TCallback& callback,
                            Args&&... args) {
        return BisectDispatch<typename SortedUnitsOf<TypeList<TUnits...>>::type, 0, sizeof...(TUnits)>::find(
            DeclarationQuery<TCallback>{type, version, &callback},
            std::forward<Args>(args)...);
    }
};

// The declaration a (UnitType, FileVersion) selects. FileVersion dispatch is
// "highest-leq": the Unit of the type whose declared FileVersion is the
// largest not exceeding the target. `typeKnown` tells a miss on the type
// apart from a miss on the version; `unitSize` is the selected
// declaration's aligned payload size and `unitFlags` the flags its units
// carry by it.
struct HighestSupportedVersion {
    bool found;
    bool typeKnown;
    VersionType highestFileVersion;
    VersionType highestUnitVersion;
    SizeType unitSize;
    FlagsType unitFlags;
};

template<class TUnit>
inline HighestSupportedVersion selectionOf() {
    return HighestSupportedVersion{true,
                                   true,
                                   TUnit::fileVersion(),
                                   TUnit::version(),
                                   aligned<SizeType>(sizeOf<TUnit>(), N2IO_DEFAULT_ALIGNMENT),
                                   walk::unitMetadataOf<TUnit>().flags};
}

template<class TList, std::size_t I, bool = (I != 0u)>
struct SelectedBelow {
    static bool select(UnitType type, HighestSupportedVersion* selected) {
        using TUnit = typename At<TList, I - 1u>::type;
        if (TUnit::type() != type) {
            return false;
        }
        *selected = selectionOf<TUnit>();
        return true;
    }
};

template<class TList, std::size_t I>
struct SelectedBelow<TList, I, false> {
    static bool select(UnitType /*type*/, HighestSupportedVersion* /*selected*/) {
        return false;
    }
};

template<class TList, std::size_t I, bool = (I != LengthOf<TList>::value)>
struct DeclaredAt {
    static bool holds(UnitType type) {
        return At<TList, I>::type::type() == type;
    }
};

template<class TList, std::size_t I>
struct DeclaredAt<TList, I, false> {
    static bool holds(UnitType /*type*/) {
        return false;
    }
};

// highestSupportedVersionOf's query: the key's version is a file version,
// compared with the one each declaration enters at. At the bound I of a
// key no declaration enters at, the unit before I selects when it is of the
// type; a miss knows the type when the unit at I is of it.
struct FileVersionQuery {
    using Result = HighestSupportedVersion;

    UnitType type;
    VersionType version;

    template<class TUnit>
    static constexpr VersionType versionOf() {
        return TUnit::fileVersion();
    }

    template<class TUnit>
    HighestSupportedVersion at() const {
        return selectionOf<TUnit>();
    }

    template<class TList, std::size_t I>
    HighestSupportedVersion boundAt() const {
        HighestSupportedVersion selected{false, false, VersionType{}, VersionType{}, SizeType{}, flags::None};
        if (!SelectedBelow<TList, I>::select(type, &selected)) {
            selected.typeKnown = DeclaredAt<TList, I>::holds(type);
        }
        return selected;
    }
};

template<class TSchema>
class DeclaresUnitList {
private:
    template<typename U>
    static auto detect(int) -> decltype(static_cast<typename U::Units*>(nullptr), std::true_type());

    template<typename>
    static std::false_type detect(...);

public:
    static const bool value = decltype(detect<TSchema>(0))::value;
};

// One bisection of TSchema's declarations: no table, no state.
template<class TSchema>
inline HighestSupportedVersion highestSupportedVersionOf(UnitType type, VersionType maxFileVersion) {
    static_assert(DeclaresUnitList<TSchema>::value,
                  "a schema n2io inserts or converts by names its declarations as `using Units = n2io::TypeList<...>;` - "
                  "ImageSchema, ExtendedSchema and DeltaSchema do");
    using Units = typename TSchema::Units;
    static_assert(HasSortedFileVersions<Units>::value,
                  "the declarations of a schema n2io inserts or converts by enter the file format in the order of "
                  "their unit versions, as ImageSchema asserts");
    return BisectDispatch<typename SortedUnitsOf<Units>::type, 0u, LengthOf<Units>::value>::find(
        FileVersionQuery{type, maxFileVersion});
}

}  // namespace impl

// Hub for schema-aware operations: one class template instantiation per
// (Signature, Version, TUnits...) carrying the wire prefix (`header` +
// `indexTable`) as direct members and dispatching over the unit pack by
// C++11 pack expansion. Zero units is a valid degenerate case (header-only
// schema).
template<SignatureType Signature, VersionType Version, typename... TUnits>
struct ImageSchema {
    using Units = TypeList<TUnits...>;

    // HasUniqueUnits, HasSortedFileVersions, HasNoNestedSlotMaps,
    // HasNoNestedUnits, HasServableNativeArrays, HasStatedKeptUnits,
    // HasOneDistributionPerUnitType, HasOneRequiredPerUnitType,
    // HasNoKeyedDerivedUnits and HasNoDependenciesOnDerived are pure
    // properties of the pack a real schema can never legitimately violate,
    // so they are auto-asserted; HasBidirectionalConverters and
    // HasAcyclicDependencies are opt-in - two units that need each other
    // declare both edges, and each then joins the other's closure. The
    // Reflect-reading traits check only the descriptors visible where the
    // schema is first instantiated.
    // Negative-case tests instantiate the traits' `TypeList<...>` forms
    // directly.
    static_assert(HasUniqueUnits<TypeList<TUnits...>>::value,
                  "Schema declares two UnitDefs sharing the same (UnitType, UnitVersion) coordinate - "
                  "forUnit dispatch would silently pick the first match and shadow the rest. "
                  "Test fixtures intending this for trait testing should use TypeList<...> directly.");
    static_assert(HasSortedFileVersions<TypeList<TUnits...>>::value,
                  "Schema declares a unit version entering the file format at or below a lower unit version of its type - "
                  "the declaration a file version selects would not be monotone in the file version, "
                  "and of two entering at one file version one would never be selected. "
                  "Test fixtures intending this for trait testing should use TypeList<...> directly.");
    static_assert(HasNoNestedSlotMaps<TypeList<TUnits...>>::value,
                  "a SlotMap is a direct unit member; nested slot maps have no identity or directory contract - "
                  "a SlotMap reached through Array, Pointer, a native array or a record's fields is refused. "
                  "Test fixtures intending this for trait testing should use TypeList<...> directly.");
    static_assert(HasNoNestedUnits<TypeList<TUnits...>>::value,
                  "a unit is a schema entry, never a record - a UnitDef-derived type reached through Array, Pointer, "
                  "a native array or a record's fields is refused. "
                  "Test fixtures intending this for trait testing should use TypeList<...> directly.");
    static_assert(HasServableNativeArrays<TypeList<TUnits...>>::value,
                  "a native array the edit engine cannot serve: an Array whose element is a native array of Arrays, "
                  "Pointers or records owning them (hold the native array in a record), or a native array of Arrays "
                  "as a keyed unit's direct member (no Column can name a row). "
                  "Test fixtures intending this for trait testing should use TypeList<...> directly.");
    static_assert(HasStatedKeptUnits<TypeList<TUnits...>>::value,
                  "a kept declaration - a UnitDef a higher UnitVersion of its UnitType follows in the schema - states "
                  "neither n2io::Readable nor n2io::NeedsConvert: add the one that holds to its UnitDef, after its "
                  "distribution. "
                  "Test fixtures intending this for trait testing should use TypeList<...> directly.");
    static_assert(HasOneDistributionPerUnitType<TypeList<TUnits...>>::value,
                  "Schema declares one UnitType under two distributions, Singleton at one UnitVersion and Partitioned at "
                  "another - a conversion keeps a unit's id, so a step onto the Singleton one would leave a Singleton at an "
                  "id past 0. State one distribution at every version of the type; a unit whose distribution changes "
                  "takes a UnitType of its own. "
                  "Test fixtures intending this for trait testing should use TypeList<...> directly.");
    static_assert(HasOneRequiredPerUnitType<TypeList<TUnits...>>::value,
                  "Schema declares one UnitType Required at one UnitVersion and not at another - isRequiredUnit "
                  "answers by the UnitType. State n2io::Required at every version of the type or at none. "
                  "Test fixtures intending this for trait testing should use TypeList<...> directly.");
    static_assert(HasNoKeyedDerivedUnits<TypeList<TUnits...>>::value,
                  "a Derived unit holds a SlotMap, or states no Reflect descriptor to show it holds none - evicting "
                  "it would strand the ids it assigned. "
                  "Test fixtures intending this for trait testing should use TypeList<...> directly.");
    static_assert(HasNoDependenciesOnDerived<TypeList<TUnits...>>::value,
                  "a unit that is not Derived depends on a Derived unit - a Derived unit may be evicted at any time, "
                  "so only a Derived unit depends on one. "
                  "Test fixtures intending this for trait testing should use TypeList<...> directly.");

    // Wire prefix: every image starts with these two structs back-to-back;
    // `viewAs<TSchema>(buffer)` reads through them.
    ImageHeader header;
    IndexTable indexTable;

    static ImageHeader expectedHeader() {
        return {Signature, Version, Endianness::native(), {}, {}, {}, {}};
    }

    // The ImageHeader::flags REQUIRED bits (high 16) this reader
    // interprets; any other high bit fails `isValidHeader`. Future breaking
    // changes carve bits here so old readers refuse the new format.
    static constexpr FlagsType kKnownRequiredFeatures = 0u;

    template<class TCallback>
    static void forEachUnit(TCallback& callback) {
        impl::UnitPackDispatch<Units>::forEachUnit(callback);
    }

    template<LookupType LT = LookupType::Linear, class TCallback, typename... Args>
    static bool forUnit(UnitType type, VersionType version, TCallback& callback, Args&&... args) {
        return impl::UnitPackDispatch<Units>::template forUnit<LT>(type, version, callback, std::forward<Args>(args)...);
    }

    // walk::SchemaFingerprint over every unit of the schema; so an extended
    // schema's value is its base's plus its delta's. Called where
    // n2io/SchemaFingerprint.h is included, elsewhere refused at compile
    // time. One walk a call, no allocation: the caller holds the value.
    // Equal for two builds of one schema laid out alike on every platform
    // the tests pin; no promise across a change of the schema, so a host
    // holds it beside bytes it can build again, never in bytes that must
    // stay readable.
    template<class TFingerprint = walk::SchemaFingerprint>
    static HashType fingerprint() {
        return impl::UnitPackDispatch<Units>::template fingerprint<TFingerprint>();
    }
};

// A base schema's unit pack plus extra units under the base's Signature
// and Version: an ImageSchema of the joined pack, so every auto-asserted
// trait judges base and extra units together. Extensions use sid4 prefixes
// distinct from the base's; an extension declaring a base UnitType at a
// DIFFERENT version is the version-chain pattern (the extension ships a
// newer layout) - `HasUniqueUnits` rejects only exact (UnitType,
// UnitVersion) duplicates, and `HasNoSharedUnitTypes` is the opt-in
// stricter rule.

template<class TBaseSchema, class... TExtraUnits>
struct ExtendedSchemaImpl;

template<SignatureType Sig, VersionType Ver, class... TBaseUnits, class... TExtraUnits>
struct ExtendedSchemaImpl<ImageSchema<Sig, Ver, TBaseUnits...>, TExtraUnits...> {
    using type = ImageSchema<Sig, Ver, TBaseUnits..., TExtraUnits...>;
};

namespace impl {

// The ImageSchema a schema type is or derives from, by derived-to-base
// deduction: declared only, read under decltype.
template<SignatureType Sig, VersionType Ver, class... TUnits>
ImageSchema<Sig, Ver, TUnits...> schemaOf(const ImageSchema<Sig, Ver, TUnits...>*);

}  // namespace impl

template<class TBaseSchema, class... TExtraUnits>
using ExtendedSchema =
    typename ExtendedSchemaImpl<decltype(impl::schemaOf(static_cast<const TBaseSchema*>(nullptr))), TExtraUnits...>::type;

// No-op callback for `TSchema::forUnit(type, version, detector)` used purely
// for its bool return: would the schema dispatch this pair?
struct UnitDispatchDetector {
    template<class TUnit>
    void operator()() {
    }
};

namespace impl {

// TTrait of each unit of a pack, in the pack's order; the trailing pad cell
// answers false for a unit the pack does not hold.
template<template<class> class TTrait, class TList>
struct TraitKeep;

template<template<class> class TTrait, class TList>
struct OneVerdictPerUnitType;

template<template<class> class TTrait, class... TUnits>
struct TraitKeep<TTrait, TypeList<TUnits...>> {
    static constexpr std::size_t kLength = sizeof...(TUnits);

    static constexpr Verdicts<kLength> verdicts() {
        return Verdicts<kLength>{{TTrait<TUnits>::value..., false}};
    }
};

template<class TList>
struct UnitTypeIn;

template<class... TUnits>
struct UnitTypeIn<TypeList<TUnits...>> {
    static bool holds(UnitType type) {
        bool found = false;
        using expander = int[];
        (void)expander{0, (found = found || TUnits::type() == type, 0)...};
        // On an empty pack this would read as unused.
        N2IO_UNUSED(type);
        return found;
    }
};

// Whether a UnitDef of TSchema whose TTrait holds is of `type`: a compare
// per such UnitDef, none for the rest.
template<class TSchema, template<class> class TTrait>
inline bool unitTypeHolds(UnitType type) {
    using Units = typename TSchema::Units;
    static_assert(OneVerdictPerUnitType<TTrait, Units>::value,
                  "isRequiredUnit and isSingletonUnit answer by the UnitType: a pack whose versions of one UnitType "
                  "answer apart is refused");
    return UnitTypeIn<typename Selected<Units, TraitKeep<TTrait, Units>, At>::type>::holds(type);
}

}  // namespace impl

// Answered by the UnitType alone, as every version the schema declares of
// it answers alike (HasOneRequiredPerUnitType, HasOneDistributionPerUnitType):
// a unit stored at a version the schema does not declare answers as its
// type's declarations do; a type the schema does not declare answers false.
template<class TSchema>
inline bool isRequiredUnit(UnitType type) {
    return impl::unitTypeHolds<TSchema, impl::HasRequiredUnit>(type);
}

template<class TSchema>
inline bool isSingletonUnit(UnitType type) {
    return impl::unitTypeHolds<TSchema, impl::HasSingletonUnit>(type);
}

// TFullSchema narrowed to the units TBaseSchema does NOT declare (matched
// on (UnitType, UnitVersion)). Extension wrappers thread it through their
// validate / convert / remap / compact dispatches so each layer touches only
// the units it ADDS: without it a fragment with two extensions would
// re-validate base units once per extension, double-count compact reclaim
// and re-remap base PersistentIds N times. Inherits TFullSchema so the wire
// prefix members and constants pass through (`viewAs<TSchema>` needs the
// header-then-IndexTable shape); `Units`, `forUnit`, `forEachUnit` and
// `fingerprint` are the delta's, computed at compile time, so a pass over a
// delta instantiates its callback for the delta's units alone. Composes:
// `DeltaSchema<ExtendedSchema<SchemaA, BUnit>, SchemaA>` leaves SchemaA's
// own extension units to SchemaA's wrapper.
template<class TFullSchema, class TBaseSchema>
struct DeltaSchema : TFullSchema {
    using Units = typename impl::DeltaUnitsOf<typename TFullSchema::Units, typename TBaseSchema::Units>::type;

    template<class TCallback>
    static void forEachUnit(TCallback& callback) {
        impl::UnitPackDispatch<Units>::forEachUnit(callback);
    }

    template<LookupType LT = LookupType::Linear, class TCallback, typename... Args>
    static bool forUnit(UnitType type, VersionType version, TCallback& callback, Args&&... args) {
        return impl::UnitPackDispatch<Units>::template forUnit<LT>(type, version, callback, std::forward<Args>(args)...);
    }

    template<class TFingerprint = walk::SchemaFingerprint>
    static HashType fingerprint() {
        return impl::UnitPackDispatch<Units>::template fingerprint<TFingerprint>();
    }
};

namespace impl {

template<class TUnits>
struct LoadClosurePack;

template<class... TUnits>
struct LoadClosurePack<TypeList<TUnits...>> {
    static constexpr std::size_t kLength = sizeof...(TUnits);

    static constexpr UnitCoords<sizeof...(TUnits)> coords() {
        return unitCoordsOf<TUnits...>();
    }

    // TUnit's position in the pack; the pack's length when the pack holds
    // no unit at its coordinates.
    template<class TUnit>
    struct PositionOf {
        static constexpr std::size_t value =
            positionOf<FirstCoord>(kLength, 0u, kLength, coords(), TUnit::type(), TUnit::version());
    };

    // Whether the pack declares the unit at TUnit's coordinates a
    // Singleton: a dependency may spell its target with another type of the
    // same coordinates, and the pack's declaration is the one read.
    template<class TUnit>
    struct HasSingletonAt {
        static constexpr bool value = TraitKeep<HasSingletonUnit, TypeList<TUnits...>>::verdicts().at(PositionOf<TUnit>::value);
    };
};

}  // namespace impl

}  // namespace n2io

// Last on purpose: SchemaIntegrity.h defines the traits forward-declared
// above and specializes them on ImageSchema / DeltaSchema, so it needs
// this header's declarations complete.
#include "n2io/SchemaIntegrity.h"
