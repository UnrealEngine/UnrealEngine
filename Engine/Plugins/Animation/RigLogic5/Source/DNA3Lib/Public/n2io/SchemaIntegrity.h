// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Compile-time whole-schema checks; a conformance sweep instantiates the
// opt-in ones. Including this header or n2io/Schema.h works.

#include "n2io/Schema.h"

namespace n2io {

// For every UnitDef with a higher UnitVersion of its UnitType in the pack,
// BOTH `UnitConverter<Unit, Successor>::exists()` and
// `UnitConverter<Successor, Unit>::exists()` must hold, the successor being
// the lowest higher version (the earliest declared on a tie). Adjacency
// suffices because convert takes a chain one adjacent step at a time
// (V1<->V3 via V2). Opt-in because upgrade-only formats and fixtures probing convert
// failure paths intentionally omit a reverse converter.

namespace impl {

// The position of unit i's successor.
struct SuccessorUnit {
    template<std::size_t N>
    static constexpr std::size_t at(std::size_t p, std::size_t none, const UnitCoords<N>& coords, std::size_t i) {
        return (coords.types[p] == coords.types[i] && coords.versions[p] > coords.versions[i]) ? p : none;
    }

    template<std::size_t N>
    static constexpr std::size_t of(std::size_t l,
                                    std::size_t r,
                                    std::size_t none,
                                    const UnitCoords<N>& coords,
                                    std::size_t /*i*/) {
        return l == none ? r : r == none ? l : coords.versions[r] < coords.versions[l] ? r : l;
    }
};

template<class TUnit, class TSuccessor, bool Chained>
struct ConvertsBothWays {
    static constexpr bool value = true;
};

template<class TUnit, class TSuccessor>
struct ConvertsBothWays<TUnit, TSuccessor, true> {
    static constexpr bool value = UnitConverter<TUnit, TSuccessor>::exists() && UnitConverter<TSuccessor, TUnit>::exists();
};

template<class TList, std::size_t I>
struct ChainStepConvertsBothWays;

template<class... TUnits, std::size_t I>
struct ChainStepConvertsBothWays<TypeList<TUnits...>, I> {
private:
    static constexpr std::size_t kSuccessor =
        positionOf<SuccessorUnit>(sizeof...(TUnits), 0u, sizeof...(TUnits), unitCoordsOf<TUnits...>(), I);
    static constexpr bool kChained = kSuccessor != sizeof...(TUnits);
    using Unit = typename At<TypeList<TUnits...>, I>::type;
    using Successor = typename At<TypeList<TUnits...>, kChained ? kSuccessor : I>::type;

public:
    static constexpr bool value = ConvertsBothWays<Unit, Successor, kChained>::value;
};

template<class TList, class TSeq>
struct ChainStepsConvertBothWays;

template<class... TUnits, std::size_t... Is>
struct ChainStepsConvertBothWays<TypeList<TUnits...>, IndexSequence<Is...>> {
    static constexpr bool value = AllOf<ChainStepConvertsBothWays<TypeList<TUnits...>, Is>::value...>::value;
};

}  // namespace impl

template<class... TUnits>
struct HasBidirectionalConverters<TypeList<TUnits...>>
    : impl::ChainStepsConvertBothWays<TypeList<TUnits...>, typename impl::MakeIndexSequence<sizeof...(TUnits)>::type> {};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasBidirectionalConverters<ImageSchema<Sig, Ver, TUnits...>> : HasBidirectionalConverters<TypeList<TUnits...>> {};

// `TypeList<ConverterPair<TSrc, TDst>, ...>` of ONLY the (TSrc, TDst) pairs
// from the pack whose `UnitConverter::exists()` holds - usually zero or a
// handful, not N^2 - in source-major declaration order. The convert
// dispatcher iterates this list instead of nesting forUnit x forUnit, so
// only real specializations instantiate a `convert` body.

template<class TSrcUnit, class TDstUnit>
struct ConverterPair {
    using SrcUnit = TSrcUnit;
    using DstUnit = TDstUnit;
};

namespace impl {

// exists() over every (src, dst) pair, one row per source.
template<std::size_t N>
struct ConverterVerdicts {
    Verdicts<N> rows[N + 1u];
    std::size_t width;

    constexpr bool at(std::size_t p) const {
        return rows[p / width].at(p % width);
    }
};

template<class TSrc, class... TDsts>
constexpr Verdicts<sizeof...(TDsts)> converterRowOf() {
    return Verdicts<sizeof...(TDsts)>{{UnitConverter<TSrc, TDsts>::exists()..., false}};
}

// Each of numSources sources paired with each of `width` destinations.
constexpr std::size_t numPairs(std::size_t numSources, std::size_t width) {
    return numSources * width;
}

constexpr std::size_t pairSource(std::size_t p, std::size_t width) {
    return p / width;
}

constexpr std::size_t pairDestination(std::size_t p, std::size_t width) {
    return p % width;
}

// Whether the pair at p holds two declarations of one UnitType.
template<std::size_t N>
constexpr bool sameTypePair(const UnitCoords<N>& coords, std::size_t p, std::size_t width) {
    return coords.types[pairSource(p, width)] == coords.types[pairDestination(p, width)];
}

// Whether the pair at p holds a declaration and one of a higher UnitVersion
// of its UnitType.
template<std::size_t N>
constexpr bool precedesInChain(const UnitCoords<N>& coords, std::size_t p, std::size_t width) {
    return sameTypePair(coords, p, width) && coords.versions[pairSource(p, width)] < coords.versions[pairDestination(p, width)];
}

template<class TList>
struct ConverterVerdictsOf;

template<class... TUnits>
struct ConverterVerdictsOf<TypeList<TUnits...>> {
    static constexpr std::size_t kLength = impl::numPairs(sizeof...(TUnits), sizeof...(TUnits));

    static constexpr ConverterVerdicts<sizeof...(TUnits)> verdicts() {
        return ConverterVerdicts<sizeof...(TUnits)>{{converterRowOf<TUnits, TUnits...>()..., Verdicts<sizeof...(TUnits)>{}},
                                                    sizeof...(TUnits)};
    }
};

template<class TList, std::size_t P>
struct ConverterPairAt;

template<class... TUnits, std::size_t P>
struct ConverterPairAt<TypeList<TUnits...>, P> {
private:
    static constexpr std::size_t kSource = pairSource(P, sizeof...(TUnits));
    static constexpr std::size_t kDestination = pairDestination(P, sizeof...(TUnits));

public:
    using type =
        ConverterPair<typename At<TypeList<TUnits...>, kSource>::type, typename At<TypeList<TUnits...>, kDestination>::type>;
};

}  // namespace impl

template<class TSchema>
struct ConverterPairs;

template<class... TUnits>
struct ConverterPairs<TypeList<TUnits...>> {
    using type =
        typename impl::Selected<TypeList<TUnits...>, impl::ConverterVerdictsOf<TypeList<TUnits...>>, impl::ConverterPairAt>::type;
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct ConverterPairs<ImageSchema<Sig, Ver, TUnits...>> : ConverterPairs<TypeList<TUnits...>> {};

// Delta units only: without this specialization the convert dispatcher
// would fire on base-unit pairs when called through an extension's wrapper.
// Delta x delta only: a step against a base version is converted by neither
// layer.
template<class TFullSchema, class TBaseSchema>
struct ConverterPairs<DeltaSchema<TFullSchema, TBaseSchema>>
    : ConverterPairs<typename DeltaSchema<TFullSchema, TBaseSchema>::Units> {};

// No two UnitDefs share a (UnitType, UnitVersion) coordinate: linear
// `forUnit` would silently fire only the first match. Distinct C++ types
// with the same coordinate fail identically - dispatch keys on values.

namespace impl {

struct DuplicateCoord {
    template<std::size_t N>
    static constexpr bool at(std::size_t p, const UnitCoords<N>& coords, std::size_t width) {
        return p / width < p % width && sameTypePair(coords, p, width) &&
               coords.versions[p / width] == coords.versions[p % width];
    }
};

}  // namespace impl

template<class TSchemaOrList>
struct HasUniqueUnits;

template<class... TUnits>
struct HasUniqueUnits<TypeList<TUnits...>> {
    static constexpr bool value = !impl::anyPosition<impl::DuplicateCoord>(0u,
                                                                           impl::numPairs(sizeof...(TUnits), sizeof...(TUnits)),
                                                                           impl::unitCoordsOf<TUnits...>(),
                                                                           sizeof...(TUnits));
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasUniqueUnits<ImageSchema<Sig, Ver, TUnits...>> : HasUniqueUnits<TypeList<TUnits...>> {};

// No extra UnitDef shares a UnitType with any base UnitDef - on UnitType
// ALONE, so same type at a different version counts as a collision here
// though `HasUniqueUnits` allows it. Opt-in because version-chain
// extensions (a new version of a base UnitType) are storable and
// dispatchable; convert does not cross the base/extension boundary - the
// (base version, extension version) step is in neither layer's
// ConverterPairs and the delta walker cannot see the base version.

namespace impl {

struct SharedType {
    template<std::size_t N, std::size_t M>
    static constexpr bool at(std::size_t p, const UnitCoords<N>& units, const UnitCoords<M>& pool, std::size_t width) {
        return units.types[p / width] == pool.types[p % width];
    }
};

}  // namespace impl

template<class TBaseSchemaOrList, class... TExtraUnits>
struct HasNoSharedUnitTypes;

template<class... TBaseUnits, class... TExtraUnits>
struct HasNoSharedUnitTypes<TypeList<TBaseUnits...>, TExtraUnits...> {
    static constexpr bool value =
        !impl::anyPosition<impl::SharedType>(0u,
                                             impl::numPairs(sizeof...(TExtraUnits), sizeof...(TBaseUnits)),
                                             impl::unitCoordsOf<TExtraUnits...>(),
                                             impl::unitCoordsOf<TBaseUnits...>(),
                                             sizeof...(TBaseUnits));
};

// The extras as a list: a `DeltaSchema`'s `Units`.
template<class... TBaseUnits, class... TExtraUnits>
struct HasNoSharedUnitTypes<TypeList<TBaseUnits...>, TypeList<TExtraUnits...>>
    : HasNoSharedUnitTypes<TypeList<TBaseUnits...>, TExtraUnits...> {};

template<SignatureType Sig, VersionType Ver, class... TBaseUnits, class... TExtraUnits>
struct HasNoSharedUnitTypes<ImageSchema<Sig, Ver, TBaseUnits...>, TExtraUnits...>
    : HasNoSharedUnitTypes<TypeList<TBaseUnits...>, TExtraUnits...> {};

// The unit pack is strictly ascending lex on (UnitType, VersionType).
// Strictness coincides with uniqueness, so under `HasUniqueUnits` it fails
// only for a pack declared out of that order.

namespace impl {

struct UnsortedCoord {
    template<std::size_t N>
    static constexpr bool at(std::size_t i, const UnitCoords<N>& coords) {
        return !coordBefore(coords, i, i + 1u);
    }
};

}  // namespace impl

template<class... TUnits>
struct HasSortedUnits<TypeList<TUnits...>> {
    static constexpr bool value = !impl::anyPosition<impl::UnsortedCoord>(0u,
                                                                          sizeof...(TUnits) == 0u ? 0u : sizeof...(TUnits) - 1u,
                                                                          impl::unitCoordsOf<TUnits...>());
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasSortedUnits<ImageSchema<Sig, Ver, TUnits...>> : HasSortedUnits<TypeList<TUnits...>> {};

// Every Required UnitDef's UnitType lies below every UnitDef's not
// Required: unit bytes lie in UnitType order, so an image's Required units
// precede the rest. Opt-in: an extension may declare a Required type.

namespace impl {

struct RequiredAfterOther {
    template<std::size_t N>
    static constexpr bool at(std::size_t p, const UnitCoords<N>& coords, const Verdicts<N>& required, std::size_t width) {
        return required.at(pairDestination(p, width)) && !required.at(pairSource(p, width)) &&
               !(coords.types[pairDestination(p, width)] < coords.types[pairSource(p, width)]);
    }
};

}  // namespace impl

template<class TSchemaOrList>
struct HasRequiredUnitsFirst;

template<class... TUnits>
struct HasRequiredUnitsFirst<TypeList<TUnits...>> {
    static constexpr bool value =
        !impl::anyPosition<impl::RequiredAfterOther>(0u,
                                                     impl::numPairs(sizeof...(TUnits), sizeof...(TUnits)),
                                                     impl::unitCoordsOf<TUnits...>(),
                                                     impl::TraitKeep<impl::HasRequiredUnit, TypeList<TUnits...>>::verdicts(),
                                                     sizeof...(TUnits));
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasRequiredUnitsFirst<ImageSchema<Sig, Ver, TUnits...>> : HasRequiredUnitsFirst<TypeList<TUnits...>> {};

// Along a type's version chain the file versions ascend strictly with the
// unit versions: no declaration enters the file format at or below the
// entry of a lower unit version of its type, so the declaration a file
// version selects (highest-leq) is monotone in the file version; of two
// entering together one would never be selected.
// Every same-type pair is judged, whatever the pack order.

namespace impl {

struct UnsortedFileVersion {
    template<std::size_t N>
    static constexpr bool at(std::size_t p, const UnitCoords<N>& coords, std::size_t width) {
        return precedesInChain(coords, p, width) && coords.fileVersions[p / width] >= coords.fileVersions[p % width];
    }
};

}  // namespace impl

template<class... TUnits>
struct HasSortedFileVersions<TypeList<TUnits...>> {
    static constexpr bool value =
        !impl::anyPosition<impl::UnsortedFileVersion>(0u,
                                                      impl::numPairs(sizeof...(TUnits), sizeof...(TUnits)),
                                                      impl::unitCoordsOf<TUnits...>(),
                                                      sizeof...(TUnits));
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasSortedFileVersions<ImageSchema<Sig, Ver, TUnits...>> : HasSortedFileVersions<TypeList<TUnits...>> {};

// Every kept declaration states its Reading. Every same-type pair is
// judged, whatever the pack order.

namespace impl {

struct UnstatedKeptUnit {
    template<std::size_t N>
    static constexpr bool at(std::size_t p, const UnitCoords<N>& coords, const Verdicts<N>& stated, std::size_t width) {
        return precedesInChain(coords, p, width) && !stated.at(p / width);
    }
};

}  // namespace impl

template<class... TUnits>
struct HasStatedKeptUnits<TypeList<TUnits...>> {
    static constexpr bool value =
        !impl::anyPosition<impl::UnstatedKeptUnit>(0u,
                                                   impl::numPairs(sizeof...(TUnits), sizeof...(TUnits)),
                                                   impl::unitCoordsOf<TUnits...>(),
                                                   impl::TraitKeep<impl::HasStatedReading, TypeList<TUnits...>>::verdicts(),
                                                   sizeof...(TUnits));
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasStatedKeptUnits<ImageSchema<Sig, Ver, TUnits...>> : HasStatedKeptUnits<TypeList<TUnits...>> {};

// Whether the versions of each unit type share TTrait's verdict. Every
// same-type pair is judged, whatever the pack order.

namespace impl {

struct MixedVerdict {
    template<std::size_t N>
    static constexpr bool at(std::size_t p, const UnitCoords<N>& coords, const Verdicts<N>& verdicts, std::size_t width) {
        return sameTypePair(coords, p, width) && verdicts.at(pairSource(p, width)) != verdicts.at(pairDestination(p, width));
    }
};

template<template<class> class TTrait, class... TUnits>
struct OneVerdictPerUnitType<TTrait, TypeList<TUnits...>> {
    static constexpr bool value = !anyPosition<MixedVerdict>(0u,
                                                             numPairs(sizeof...(TUnits), sizeof...(TUnits)),
                                                             unitCoordsOf<TUnits...>(),
                                                             TraitKeep<TTrait, TypeList<TUnits...>>::verdicts(),
                                                             sizeof...(TUnits));
};

}  // namespace impl

// The versions of a unit type share their Distribution: a conversion keeps
// a unit's id, so a step from a Partitioned declaration onto a Singleton
// one would leave a Singleton at an id past 0, which the UnitLayout gate
// refuses and no handle reads.
template<class... TUnits>
struct HasOneDistributionPerUnitType<TypeList<TUnits...>>
    : impl::OneVerdictPerUnitType<impl::HasSingletonUnit, TypeList<TUnits...>> {};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasOneDistributionPerUnitType<ImageSchema<Sig, Ver, TUnits...>> : HasOneDistributionPerUnitType<TypeList<TUnits...>> {};

template<class... TUnits>
struct HasOneRequiredPerUnitType<TypeList<TUnits...>> : impl::OneVerdictPerUnitType<impl::HasRequiredUnit, TypeList<TUnits...>> {
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasOneRequiredPerUnitType<ImageSchema<Sig, Ver, TUnits...>> : HasOneRequiredPerUnitType<TypeList<TUnits...>> {};

// The DependsOn graph has no cycle through distinct UnitDef types.
// Self-edges are excluded: the walk holds the ids it has visited, so a self
// edge's ranges end where they repeat. A cycle between distinct types
// over-keeps regardless of the Relations involved, so the check is sound for
// the built-in relation set; new Relations must be re-analysed.

namespace impl {

template<class TList>
struct Targets;

template<class... Deps>
struct Targets<DependencyList<Deps...>> {
    using type = TypeList<typename Deps::Unit...>;
};

// Everything reachable from Start, breadth-first: Visited collects every
// type entered, ReachStep branches on Contains<First, Visited> at the type
// level. One set per start type, shared by every unit depending on it.
template<class Frontier, class Visited>
struct ReachImpl;

template<class Visited>
struct ReachImpl<TypeList<>, Visited> {
    using type = Visited;
};

template<class First, class RestPack, class Visited, bool FirstVisited>
struct ReachStep;

template<class First, class... Rest, class Visited>
struct ReachStep<First, TypeList<Rest...>, Visited, true> {
    using type = typename ReachImpl<TypeList<Rest...>, Visited>::type;
};

template<class First, class... Rest, class Visited>
struct ReachStep<First, TypeList<Rest...>, Visited, false> {
    using FirstDeps = typename Targets<typename First::DependsOn>::type;
    using type =
        typename ReachImpl<typename Concat<TypeList<Rest...>, FirstDeps>::type, typename PushFront<First, Visited>::type>::type;
};

template<class First, class... Rest, class Visited>
struct ReachImpl<TypeList<First, Rest...>, Visited> {
    using type = typename ReachStep<First, TypeList<Rest...>, Visited, Contains<First, Visited>::value>::type;
};

template<class Start>
struct ReachSet {
    using type = typename ReachImpl<TypeList<Start>, TypeList<>>::type;
};

// Is U reachable from any of its non-self direct dependencies?
template<class U, class DepPack>
struct AnyDepReaches;

template<class U, class... Deps>
struct AnyDepReaches<U, TypeList<Deps...>> {
    static constexpr bool value =
        AnyOf<(!std::is_same<Deps, U>::value && Contains<U, typename ReachSet<Deps>::type>::value)...>::value;
};

template<class U>
struct HasCycleStartingAt {
    using Deps = typename Targets<typename U::DependsOn>::type;
    static constexpr bool value = AnyDepReaches<U, Deps>::value;
};

}  // namespace impl

template<class TSchemaOrList>
struct HasAcyclicDependencies;

template<class... TUnits>
struct HasAcyclicDependencies<TypeList<TUnits...>> {
    static constexpr bool value = impl::AllOf<!impl::HasCycleStartingAt<TUnits>::value...>::value;
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasAcyclicDependencies<ImageSchema<Sig, Ver, TUnits...>> : HasAcyclicDependencies<TypeList<TUnits...>> {};

// Every SlotMap is a DIRECT unit member. Ordinal-directory maintenance,
// copy identity and paired comparison serve only that shape; a SlotMap
// reached through Array, Pointer, a native array or a record's fields
// would compile and walk, yet keep no directory and duplicate its ids on
// element copy. Undescribed units and records have no fields to validate.

namespace impl {

template<class TField>
using FieldValueOf = typename std::remove_cv<typename TField::Value>::type;

// T itself, or anything it holds through Array / Pointer / native-array
// elements and described records' fields.
template<class T, bool Described = HasDescribedFields<T>::value>
struct ContainsSlotMap;

template<class TList>
struct AnyFieldContainsSlotMap;

template<class... TFields>
struct AnyFieldContainsSlotMap<TypeList<TFields...>> {
    static constexpr bool value = AnyOf<ContainsSlotMap<FieldValueOf<TFields>>::value...>::value;
};

template<class T>
struct ContainsSlotMap<T, true> {
    static constexpr bool value = AnyFieldContainsSlotMap<typename Reflect<T>::Fields::List>::value;
};

template<class T>
struct ContainsSlotMap<T, false> {
    static constexpr bool value = false;
};

template<std::uint16_t OTV>
struct ContainsSlotMap<SlotMap<OTV>, false> {
    static constexpr bool value = true;
};

template<class U>
struct ContainsSlotMap<Array<U>, false> : ContainsSlotMap<typename std::remove_cv<U>::type> {};

template<class U>
struct ContainsSlotMap<Pointer<U>, false> : ContainsSlotMap<typename std::remove_cv<U>::type> {};

template<class U, std::size_t N>
struct ContainsSlotMap<U[N], false> : ContainsSlotMap<typename std::remove_cv<U>::type> {};

// The UnitDef surface every schema unit inherits.
template<typename T>
class IsUnitDeclaration {
private:
    template<typename U>
    static auto detect(int) -> decltype(static_cast<VersionType>(U::fileVersion()),
                                        static_cast<typename U::Distribution*>(nullptr),
                                        std::true_type());

    template<typename>
    static std::false_type detect(...);

public:
    static constexpr bool value = decltype(detect<T>(0))::value;
};

// A unit is a schema entry, never a record: T itself, or anything it holds
// through Array / Pointer / native-array elements and described records'
// fields, is UnitDef-derived. Read off the types, so a unit nested below a
// field is seen whether or not its own descriptor is visible yet.
template<class T, bool Described = HasDescribedFields<T>::value>
struct ContainsUnit;

template<class TList>
struct AnyFieldContainsUnit;

template<class... TFields>
struct AnyFieldContainsUnit<TypeList<TFields...>> {
    static constexpr bool value = AnyOf<ContainsUnit<FieldValueOf<TFields>>::value...>::value;
};

template<class T>
struct ContainsUnit<T, true> {
    static constexpr bool value = IsUnitDeclaration<T>::value || AnyFieldContainsUnit<typename Reflect<T>::Fields::List>::value;
};

template<class T>
struct ContainsUnit<T, false> {
    static constexpr bool value = IsUnitDeclaration<T>::value;
};

template<class U>
struct ContainsUnit<Array<U>, false> : ContainsUnit<typename std::remove_cv<U>::type> {};

template<class U>
struct ContainsUnit<Pointer<U>, false> : ContainsUnit<typename std::remove_cv<U>::type> {};

template<class U, std::size_t N>
struct ContainsUnit<U[N], false> : ContainsUnit<typename std::remove_cv<U>::type> {};

template<class TList>
struct FieldsHoldNoUnit;

template<class... TFields>
struct FieldsHoldNoUnit<TypeList<TFields...>> {
    static constexpr bool value = AllOf<!ContainsUnit<FieldValueOf<TFields>>::value...>::value;
};

template<class TUnit, bool Described = HasDescribedFields<TUnit>::value>
struct UnitHoldsNoUnit {
    static constexpr bool value = true;
};

template<class TUnit>
struct UnitHoldsNoUnit<TUnit, true> {
    static constexpr bool value = FieldsHoldNoUnit<typename Reflect<TUnit>::Fields::List>::value;
};

// A field's SlotMap, if any, IS the field.
template<class TField>
struct FieldSlotMapDirect {
    static constexpr bool value = IsSlotMapValue<FieldValueOf<TField>>::value || !ContainsSlotMap<FieldValueOf<TField>>::value;
};

template<class TList>
struct FieldSlotMapsDirect;

template<class... TFields>
struct FieldSlotMapsDirect<TypeList<TFields...>> {
    static constexpr bool value = AllOf<FieldSlotMapDirect<TFields>::value...>::value;
};

template<class TUnit, bool Described = HasDescribedFields<TUnit>::value>
struct UnitSlotMapsDirect {
    static constexpr bool value = true;
};

template<class TUnit>
struct UnitSlotMapsDirect<TUnit, true> {
    static constexpr bool value = FieldSlotMapsDirect<typename Reflect<TUnit>::Fields::List>::value;
};

}  // namespace impl

template<class TSchemaOrList>
struct HasNoNestedSlotMaps;

template<class... TUnits>
struct HasNoNestedSlotMaps<TypeList<TUnits...>> {
    static constexpr bool value = impl::AllOf<impl::UnitSlotMapsDirect<TUnits>::value...>::value;
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasNoNestedSlotMaps<ImageSchema<Sig, Ver, TUnits...>> : HasNoNestedSlotMaps<TypeList<TUnits...>> {};

template<class TSchemaOrList>
struct HasNoNestedUnits;

template<class... TUnits>
struct HasNoNestedUnits<TypeList<TUnits...>> {
    static constexpr bool value = impl::AllOf<impl::UnitHoldsNoUnit<TUnits>::value...>::value;
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasNoNestedUnits<ImageSchema<Sig, Ver, TUnits...>> : HasNoNestedUnits<TypeList<TUnits...>> {};

namespace impl {

template<class TUnit, bool Derived = TUnit::kDerived>
struct UnitAssignsNoIdIfDerived {
    static constexpr bool value = true;
};

// An undescribed unit shows no fields, so a Derived one must be described
// where the schema instantiates: absent or declared later, it is refused.
template<class TUnit>
struct UnitAssignsNoIdIfDerived<TUnit, true> {
    static constexpr bool value = HasDescribedFields<TUnit>::value && !ContainsSlotMap<TUnit>::value;
};

// The declaration an edge lands on: the pack's at the target's coordinates
// - an edge may spell its target with another type of them - and the
// target's own where the pack holds none.
template<class TPack, class TTarget>
struct TargetDerivedIn;

template<class... TUnits, class TTarget>
struct TargetDerivedIn<TypeList<TUnits...>, TTarget> {
    static constexpr std::size_t kAt = LoadClosurePack<TypeList<TUnits...>>::template PositionOf<TTarget>::value;
    static constexpr bool value =
        kAt < sizeof...(TUnits) ? TraitKeep<HasDerivedUnit, TypeList<TUnits...>>::verdicts().at(kAt) : TTarget::kDerived;
};

template<class TPack, class TTargets>
struct AnyTargetDerivedIn;

template<class TPack, class... TTargets>
struct AnyTargetDerivedIn<TPack, TypeList<TTargets...>> {
    static constexpr bool value = AnyOf<TargetDerivedIn<TPack, TTargets>::value...>::value;
};

// A Derived unit's own edges are not read: any target is allowed it.
template<class TPack, class TUnit, bool Derived = TUnit::kDerived>
struct UnitDependsOnNoDerived {
    static constexpr bool value = !AnyTargetDerivedIn<TPack, typename Targets<typename TUnit::DependsOn>::type>::value;
};

template<class TPack, class TUnit>
struct UnitDependsOnNoDerived<TPack, TUnit, true> {
    static constexpr bool value = true;
};

// A pack declaring no Derived unit reads no unit's edges.
template<class TList, bool AnyDerived>
struct NoDependenciesOnDerived {
    static constexpr bool value = true;
};

template<class... TUnits>
struct NoDependenciesOnDerived<TypeList<TUnits...>, true> {
    static constexpr bool value = AllOf<UnitDependsOnNoDerived<TypeList<TUnits...>, TUnits>::value...>::value;
};

}  // namespace impl

template<class... TUnits>
struct HasNoKeyedDerivedUnits<TypeList<TUnits...>> {
    static constexpr bool value = impl::AllOf<impl::UnitAssignsNoIdIfDerived<TUnits>::value...>::value;
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasNoKeyedDerivedUnits<ImageSchema<Sig, Ver, TUnits...>> : HasNoKeyedDerivedUnits<TypeList<TUnits...>> {};

template<class... TUnits>
struct HasNoDependenciesOnDerived<TypeList<TUnits...>>
    : impl::NoDependenciesOnDerived<TypeList<TUnits...>, impl::AnyOf<TUnits::kDerived...>::value> {};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasNoDependenciesOnDerived<ImageSchema<Sig, Ver, TUnits...>> : HasNoDependenciesOnDerived<TypeList<TUnits...>> {};

// A declared shape the edit engine cannot lay out fails here, at the
// declaration, never at its first resize. Two native-array shapes are
// declarable yet unservable: an Array whose ELEMENT is a native array of
// offset owners (the region engine lays elements as scalars, containers or
// described records - a native array is none of them), and a native array of
// Arrays as a keyed unit's direct member (no Column can name a row, so the
// keyed table can never classify it). Native arrays of offset-free elements
// and of records, and native arrays of Arrays on keyless owners, are served.

namespace impl {

// Whether T carries Array / Pointer / SlotMap headers: itself, or through a
// described record's fields or a native array's elements. The public tier
// cannot read reflect::HasOwnedOffsets, so the rule is restated here.
template<class T, bool Described = HasDescribedFields<T>::value>
struct OwnsOffsets;

template<class TList>
struct AnyFieldOwnsOffsets;

template<class... TFields>
struct AnyFieldOwnsOffsets<TypeList<TFields...>> {
    static constexpr bool value = AnyOf<OwnsOffsets<FieldValueOf<TFields>>::value...>::value;
};

template<class T>
struct OwnsOffsets<T, true> {
    static constexpr bool value = AnyFieldOwnsOffsets<typename Reflect<T>::Fields::List>::value;
};

template<class T>
struct OwnsOffsets<T, false> {
    static constexpr bool value = false;
};

template<class U>
struct OwnsOffsets<Array<U>, false> : std::true_type {};

template<class U>
struct OwnsOffsets<Pointer<U>, false> : std::true_type {};

template<std::uint16_t OTV>
struct OwnsOffsets<SlotMap<OTV>, false> : std::true_type {};

template<class U, std::size_t N>
struct OwnsOffsets<U[N], false> : OwnsOffsets<typename std::remove_cv<U>::type> {};

// T, or anything it holds, is an Array whose element is a native array of
// offset owners.
template<class T, bool Described = HasDescribedFields<T>::value>
struct ListsNativeArrayOfOffsetOwners;

template<class TList>
struct AnyFieldListsNativeArrayOfOffsetOwners;

template<class... TFields>
struct AnyFieldListsNativeArrayOfOffsetOwners<TypeList<TFields...>> {
    static constexpr bool value = AnyOf<ListsNativeArrayOfOffsetOwners<FieldValueOf<TFields>>::value...>::value;
};

template<class T>
struct ListsNativeArrayOfOffsetOwners<T, true> {
    static constexpr bool value = AnyFieldListsNativeArrayOfOffsetOwners<typename Reflect<T>::Fields::List>::value;
};

template<class T>
struct ListsNativeArrayOfOffsetOwners<T, false> {
    static constexpr bool value = false;
};

template<class U>
struct ListsNativeArrayOfOffsetOwners<Array<U>, false> {
    using Element = typename std::remove_cv<U>::type;
    static constexpr bool value =
        (std::is_array<Element>::value && OwnsOffsets<Element>::value) || ListsNativeArrayOfOffsetOwners<Element>::value;
};

template<class U>
struct ListsNativeArrayOfOffsetOwners<Pointer<U>, false> : ListsNativeArrayOfOffsetOwners<typename std::remove_cv<U>::type> {};

template<class U, std::size_t N>
struct ListsNativeArrayOfOffsetOwners<U[N], false> : ListsNativeArrayOfOffsetOwners<typename std::remove_cv<U>::type> {};

template<class TUnit, bool Described = HasDescribedFields<TUnit>::value>
struct UnitListsNativeArrayOfOffsetOwners {
    static constexpr bool value = false;
};

template<class TUnit>
struct UnitListsNativeArrayOfOffsetOwners<TUnit, true> {
    static constexpr bool value = AnyFieldListsNativeArrayOfOffsetOwners<typename Reflect<TUnit>::Fields::List>::value;
};

// A field that is a native array of Arrays.
template<class T>
struct IsNativeArrayOfArrays : std::false_type {};

template<class U, std::size_t N>
struct IsNativeArrayOfArrays<Array<U>[N]> : std::true_type {};

template<class TList>
struct AnyFieldIsNativeArrayOfArrays;

template<class... TFields>
struct AnyFieldIsNativeArrayOfArrays<TypeList<TFields...>> {
    static constexpr bool value = AnyOf<IsNativeArrayOfArrays<FieldValueOf<TFields>>::value...>::value;
};

template<class TUnit, bool Described = HasDescribedFields<TUnit>::value>
struct KeyedUnitHoldsNativeArrayOfArrays {
    static constexpr bool value = false;
};

// The keyed question is asked only of a unit holding such a field:
// IsKeyedTable builds the unit's whole column table, and in a translation
// unit that merely names the schema nothing else would.
template<class TUnit>
struct KeyedUnitHoldsNativeArrayOfArrays<TUnit, true> {
    static constexpr bool value = std::conditional<AnyFieldIsNativeArrayOfArrays<typename Reflect<TUnit>::Fields::List>::value,
                                                   IsKeyedTable<TUnit>,
                                                   std::false_type>::type::value;
};

template<class TUnit>
struct UnitServesNativeArrays {
    static constexpr bool value =
        !UnitListsNativeArrayOfOffsetOwners<TUnit>::value && !KeyedUnitHoldsNativeArrayOfArrays<TUnit>::value;
};

}  // namespace impl

template<class TSchemaOrList>
struct HasServableNativeArrays;

template<class... TUnits>
struct HasServableNativeArrays<TypeList<TUnits...>> {
    static constexpr bool value = impl::AllOf<impl::UnitServesNativeArrays<TUnits>::value...>::value;
};

template<SignatureType Sig, VersionType Ver, class... TUnits>
struct HasServableNativeArrays<ImageSchema<Sig, Ver, TUnits...>> : HasServableNativeArrays<TypeList<TUnits...>> {};

}  // namespace n2io
