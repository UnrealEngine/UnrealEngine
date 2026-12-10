// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Flags.h"
#include "n2io/Macros.h"
#include "n2io/Manifest.h"
#include "n2io/TypeDefs.h"
#include "n2io/UnitMetadata.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cassert>
#include <cstddef>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// What a library asking a filter states to it about the units asked: a
// struct of that library's derived from this one, which a filter of the
// same library casts to the type it expects. n2io reads nothing of it.
struct FilterContext {};

// One stored unit: its key, its partition, its bits and the entries it is
// stored among. The bits are the persistent bits of its entry (Index::flags &
// kPersistentMask), the declared bits (kDeclaredFlagsMask) among them the
// declaration's where a schema the asker holds declares (type, version) - a
// stored declared bit is neither trusted nor needed there - and with
// flags::Unknown, the one runtime bit a query carries, where none does. An
// asker states the declarations of the schemas it holds: n2io's verbs the
// image's, a verb's scope also those it holds beside the image's. The
// members lie in Index order: the copy out of an entry is its first 24
// bytes, which measured 3 instructions an ask fewer than the key order in
// gcc-11's filtered read walk.
struct UnitQuery {
    // Reads `entry`'s flags word with no lock: no thread beside the image's
    // owner writes it - on a streaming backing init alone does, a fetch
    // writes no entry's flags.
    UnitQuery(const Index& entry, const UnitMetadata* declaration, const IndexTable* table_) :
        UnitQuery{entry.type, entry.version, entry.id, entry.assetId, entry.fragmentId, entry.flags, declaration, table_} {
    }

    // `declaration`: (type, version)'s, or one of the type's at another
    // version where the schema declares the type at other versions alone;
    // read here alone, its version telling the two apart. Null: declared by
    // none. Of another version's, the query takes flags::Partitioned and
    // flags::Required alone - both the type's, every version stating them
    // alike - and flags::Derived clear where the type is Required, no
    // version of it Derived; it is otherwise as where none declares: the
    // entry's bits and flags::Unknown. Of a declaration's flags
    // kDeclaredFlagsMask alone is read: one a caller forms may hold more. A
    // query is handed the whole declaration so that it can read more.
    UnitQuery(UnitType type_,
              VersionType version_,
              UnitId id_,
              AssetId assetId_,
              FragmentId fragmentId_,
              FlagsType flags_,
              const UnitMetadata* declaration,
              const IndexTable* table_) :
        type{type_},
        version{version_},
        assetId{assetId_},
        fragmentId{fragmentId_},
        id{id_},
        flags{
            declaration == nullptr ? (flags_ & kPersistentMask) | flags::Unknown
            : declaration->version == version_
                ? (flags_ & kPersistentMask & ~kDeclaredFlagsMask) | (declaration->flags & kDeclaredFlagsMask)
                : (flags_ & kPersistentMask &
                   ~((declaration->flags & flags::Required) != 0u ? kDeclaredFlagsMask : flags::Partitioned | flags::Required)) |
                      (declaration->flags & (flags::Partitioned | flags::Required)) | flags::Unknown},
        table{table_} {
    }

    UnitType type;
    VersionType version;
    AssetId assetId;
    FragmentId fragmentId;
    UnitId id;
    FlagsType flags;
    // The entries the unit is stored among, read at the ask; null: the asker
    // states none. Its length is true: every entry lies in the asker's bytes.
    // Its key order is not: the Hash gate and a save state a table that
    // passed the length check alone, so a filter bisecting it reads inside
    // its length and may reach a wrong verdict. A filter reads the entries'
    // keys and flags words alone: an entry's ptr, size and status() and the
    // unit behind it may be written or moved while it is asked, as some asks
    // run outside a streaming image's lock.
    const IndexTable* table;
};

// Keys with no entry behind them: the units first..last (both ends
// inclusive, first <= last) of one (type, version) of the partition
// (assetId, fragmentId).
struct UnitRangeQuery {
    UnitRangeQuery(UnitType type_, VersionType version_, UnitId first_, UnitId last_, AssetId assetId_, FragmentId fragmentId_) :
        type{type_},
        version{version_},
        first{first_},
        last{last_},
        assetId{assetId_},
        fragmentId{fragmentId_} {
    }

    // The range holding `unit`'s key alone.
    explicit UnitRangeQuery(const UnitQuery& unit) :
        UnitRangeQuery{unit.type, unit.version, unit.id, unit.id, unit.assetId, unit.fragmentId} {
    }

    UnitType type;
    VersionType version;
    UnitId first;
    UnitId last;
    AssetId assetId;
    FragmentId fragmentId;
};

// Per-Unit selection during load: rejected entries are skipped entirely
// (stream seeked past, no image space, no Index entry). `nullptr` loads
// unfiltered. A unit isUnitNeeded needs is never refused by
// isUnitRangeNeeded over a range holding its key. `context` is null where
// the asker states none, as n2io's own verbs do. A filter that asks another
// hands on the query and the context it was handed to the same ask.
N2IO_IGNORE_WEAK_VTABLES_PUSH
struct ImageFilter {
    virtual ~ImageFilter() = default;

    // Exact: is this unit needed?
    virtual bool isUnitNeeded(const UnitQuery& unit, const FilterContext* context) const = 0;

    // Conservative: may a unit of the range be needed? False only where none
    // can be; a filter that cannot prune a range returns true. A wrong true
    // costs time (a closure's confirm then asks the stored units one by
    // one), a wrong false loses
    // units for good. Decided without visiting the ids between: an end is an
    // id of an attacker-controlled Index entry or of a relation's range,
    // which reaches kLastUnitId, so the call costs what the filter holds,
    // never the length of the range.
    virtual bool isUnitRangeNeeded(const UnitRangeQuery& range, const FilterContext* context) const = 0;

    // No unit outside the range is needed: every key either ask accepts
    // lies inside, and a range of one key states that key is needed. A
    // filter that can need a unit its inner refuses does not forward its
    // inner's range alone; one that can refuse a unit its inner needs does
    // not forward a one-key range.
    virtual UnitKeyRange keyRange() const {
        return everyUnitKey();
    }
};

// The one unit of a partition a key names: (type, version, id), or (type,
// id) at any version - the version twins of a (type, id) a crafted table
// carries both pass. The partition ids are not consulted: within a
// partition the tuple is unique, and a scope is one partition.
struct ExactUnitFilter : ImageFilter {
    ExactUnitFilter(UnitType type_, UnitId id_) :
        type{type_},
        version{0u},
        id{id_},
        anyVersion{true} {
    }

    ExactUnitFilter(UnitType type_, VersionType version_, UnitId id_) :
        type{type_},
        version{version_},
        id{id_},
        anyVersion{false} {
    }

    bool isUnitNeeded(const UnitQuery& unit, const FilterContext* /*context*/) const override {
        return holdsKeyIn(UnitRangeQuery{unit});
    }

    bool isUnitRangeNeeded(const UnitRangeQuery& range, const FilterContext* /*context*/) const override {
        return holdsKeyIn(range);
    }

    UnitKeyRange keyRange() const override {
        if (anyVersion) {
            return UnitKeyRange{UnitKey{type, 0u, 0u}, UnitKey{type, 0xFFFFFFFFu, kLastUnitId}};
        }
        return UnitKeyRange{UnitKey{type, version, id}, UnitKey{type, version, id}};
    }

    bool holdsKeyIn(const UnitRangeQuery& range) const {
        return range.type == type && range.first <= id && id <= range.last && (anyVersion || range.version == version);
    }

    UnitType type;
    VersionType version;
    UnitId id;
    bool anyVersion;
};

// The units of a partition whose type is one of `types` (`length` of
// them, a view the caller keeps alive through the filter's use); the
// partition ids are not consulted.
struct UnitTypeFilter : ImageFilter {
    UnitTypeFilter(const UnitType* types_, std::size_t length_) :
        types{types_},
        length{length_} {
    }

    bool isUnitNeeded(const UnitQuery& unit, const FilterContext* /*context*/) const override {
        return holdsType(unit.type);
    }

    bool isUnitRangeNeeded(const UnitRangeQuery& range, const FilterContext* /*context*/) const override {
        return holdsType(range.type);
    }

    UnitKeyRange keyRange() const override {
        if (length == 0u) {
            return UnitKeyRange{everyUnitKey().last, everyUnitKey().first};
        }
        UnitType lowest = types[0];
        UnitType highest = types[0];
        for (std::size_t k = 1; k < length; ++k) {
            lowest = types[k] < lowest ? types[k] : lowest;
            highest = types[k] > highest ? types[k] : highest;
        }
        return UnitKeyRange{UnitKey{lowest, 0u, 0u}, UnitKey{highest, 0xFFFFFFFFu, kLastUnitId}};
    }

    bool holdsType(UnitType type) const {
        for (std::size_t k = 0; k < length; ++k) {
            if (types[k] == type) {
                return true;
            }
        }
        return false;
    }

    const UnitType* types;
    std::size_t length;
};

// The units whose query carries every bit of `withFlags` and no bit of
// `withoutFlags`, of those `inner` needs (null: every unit; it outlives
// this filter). The bits are the query's. A range is never pruned by flags.
// A query carries no runtime bit but flags::Unknown, so a filter naming
// another is a defect: in `withFlags` it would select nothing, in
// `withoutFlags` it would be ignored.
struct UnitFlagsFilter : ImageFilter {
    UnitFlagsFilter(FlagsType withFlags_, FlagsType withoutFlags_, const ImageFilter* inner_ = nullptr) :
        withFlags{withFlags_},
        withoutFlags{withoutFlags_},
        inner{inner_} {
        assert(((withFlags | withoutFlags) & kRuntimeFlagsMask & ~flags::Unknown) == 0u &&
               "UnitFlagsFilter: a runtime bit no query carries");
    }

    bool isUnitNeeded(const UnitQuery& unit, const FilterContext* context) const override {
        return (unit.flags & withFlags) == withFlags && (unit.flags & withoutFlags) == 0u &&
               (inner == nullptr || inner->isUnitNeeded(unit, context));
    }

    bool isUnitRangeNeeded(const UnitRangeQuery& range, const FilterContext* context) const override {
        return inner == nullptr || inner->isUnitRangeNeeded(range, context);
    }

    // inner's range, widened to its type where that is one key.
    UnitKeyRange keyRange() const override {
        if (inner == nullptr) {
            return everyUnitKey();
        }
        const UnitKeyRange range = inner->keyRange();
        if (range.first == range.last) {
            return UnitKeyRange{UnitKey{range.first.type, 0u, 0u}, UnitKey{range.first.type, 0xFFFFFFFFu, kLastUnitId}};
        }
        return range;
    }

    FlagsType withFlags;
    FlagsType withoutFlags;
    const ImageFilter* inner;
};

// The units `one` or `other` needs; an operand may itself be a
// UnionFilter. Both are non-null (an assert guards it) and outlive this
// filter.
struct UnionFilter : ImageFilter {
    UnionFilter(const ImageFilter* one_, const ImageFilter* other_) :
        one{one_},
        other{other_} {
        assert(one != nullptr && other != nullptr && "UnionFilter: a null operand");
    }

    bool isUnitNeeded(const UnitQuery& unit, const FilterContext* context) const override {
        return one->isUnitNeeded(unit, context) || other->isUnitNeeded(unit, context);
    }

    bool isUnitRangeNeeded(const UnitRangeQuery& range, const FilterContext* context) const override {
        return one->isUnitRangeNeeded(range, context) || other->isUnitRangeNeeded(range, context);
    }

    // The hull of the two ranges; an empty one adds no key.
    UnitKeyRange keyRange() const override {
        const UnitKeyRange a = one->keyRange();
        const UnitKeyRange b = other->keyRange();
        if (b.last < b.first) {
            return a;
        }
        if (a.last < a.first) {
            return b;
        }
        return UnitKeyRange{b.first < a.first ? b.first : a.first, a.last < b.last ? b.last : a.last};
    }

    const ImageFilter* one;
    const ImageFilter* other;
};
N2IO_IGNORE_WEAK_VTABLES_POP

}  // namespace n2io
