// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Hash.h"
#include "n2io/Macros.h"
#include "n2io/TypeDefs.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// 16-bit tag for a schema-owned object category, propagated through
// PersistentId and Buffer's slot-map binding. Schema layers declare
// `constexpr n2io::ObjectType Joint{0x0001};`; 0x0000 is reserved for
// "invalid / unbound".

struct ObjectType {
    std::uint16_t value;

    constexpr ObjectType() :
        value(0u) {
    }
    explicit constexpr ObjectType(std::uint16_t v) :
        value(v) {
    }
};

inline constexpr bool operator==(ObjectType a, ObjectType b) {
    return a.value == b.value;
}
inline constexpr bool operator!=(ObjectType a, ObjectType b) {
    return a.value != b.value;
}

// Slot-map sentinel for an id with no resolution in the current table
// (filtered, deleted, or never assigned); `Buffer<T>::has(k)` is false.
static constexpr LengthType kInvalidSlot = ~LengthType{0};

// Returned by the ordinal source when none is wired or the counter would
// exceed `kMaxOrdinal`; a resize then grows without assigning and the new
// slots stay default-constructed.
static constexpr std::uint32_t kInvalidOrdinal = ~static_cast<std::uint32_t>(0);

// POLICY ceiling on ordinals, deliberately far below the 32-bit wire field:
// it bounds the paged ordinal->slot directory's worst case against a
// crafted persisted counter or stored id driving allocation on
// assign/adopt. 16M per (db, asset, fragment, type) is four orders above observed
// rigs; raising it is a policy change, not a wire change. The ordinal
// source returns kInvalidOrdinal past it and the unit-layout validator
// rejects stored ordinals beyond it.
static constexpr std::uint32_t kMaxOrdinal = 0x00FFFFFEu;

// Paged ordinal->slot map geometry (Array<Array<LengthType>>): page p
// covers ordinals [p << kSlotMapPageBits, (p + 1) << kSlotMapPageBits) and
// stores a PREFIX of that range - entries at or past its stored length are
// unmapped. Pages grow geometrically from kSlotMapPageQuantum as ordinals
// land in them and compact trims each back to its last live entry, so
// stored bytes track the OCCUPIED range on both axes. Lookup is O(1); a
// single high ordinal costs its own small page plus the page table (<=64KB
// at the ceiling), never a ceiling-sized dense map.
static constexpr std::uint32_t kSlotMapPageBits = 12u;
static constexpr std::uint32_t kSlotMapPageMask = (1u << kSlotMapPageBits) - 1u;
static constexpr LengthType kSlotMapPageSpan = LengthType{1} << kSlotMapPageBits;
static constexpr LengthType kSlotMapPageQuantum = LengthType{8};

// The DatabaseId authoring convention: fnv1a64qword of `databaseName`,
// xor-folded to 32 bits, so independently authored rigs of one database
// agree without coordination. A nameless rig maps to DatabaseId{0},
// keeping "no database" the all-zero identity. Two names sharing an id
// aggregate as one database. NON-CRYPTOGRAPHIC.
inline DatabaseId databaseIdOf(const char* databaseName, std::size_t length) {
    if (length == 0u) {
        return DatabaseId{0u};
    }
    const HashType h = fnv1a64qword(databaseName, length);
    return DatabaseId{static_cast<std::uint32_t>(h ^ (h >> 32))};
}

// 128-bit stable object handle. Bit budget (high -> low):
//   127..96 - DatabaseId  (32 bits)
//    95..72 - AssetId     (24 bits)
//    71..48 - FragmentId  (24 bits)
//    47..16 - Ordinal     (32 bits, per (db, asset, frag, type))
//    15..0  - ObjectType  (16 bits)
// Stored as two uint64 words (no native 128-bit integer required):
//   hi: [DatabaseId : 32][AssetId : 24][FragmentId-hi : 8]
//   lo: [FragmentId-lo : 16][Ordinal : 32][ObjectType : 16]
// FragmentId straddles the boundary because three 24-bit fields do not
// pack into one word. Ordinals are assigned monotonically per (DatabaseId,
// AssetId, FragmentId, ObjectType) and never reused. Every bit is
// identity-bearing: ids differing only in DatabaseId are NOT equal.

struct IdSpace;

struct PersistentId {
    std::uint64_t hi;
    std::uint64_t lo;

    constexpr PersistentId() :
        hi{0},
        lo{0} {
    }

    constexpr explicit PersistentId(std::uint64_t high, std::uint64_t low) :
        hi{high},
        lo{low} {
    }

    // Shared by encode and decode so they cannot drift apart. FragmentId
    // straddles the words: its high byte ends `hi`, its low 16 bits open `lo`.
    static constexpr std::uint64_t kFragmentIdMask = 0x0000000000FFFFFFull;
    static constexpr std::uint64_t kFragmentIdHiMask = 0x00000000000000FFull;
    static constexpr std::uint64_t kFragmentIdLoMask = 0x000000000000FFFFull;
    static constexpr unsigned kFragmentIdLoBits = 16u;
    static constexpr unsigned kFragmentIdLoShift = 48u;
    static constexpr std::uint64_t kAssetIdMask = 0x0000000000FFFFFFull;
    static constexpr std::uint64_t kOrdinalMask = 0x00000000FFFFFFFFull;
    static constexpr std::uint64_t kObjectTypeMask = 0x000000000000FFFFull;

    constexpr DatabaseId databaseId() const {
        return static_cast<DatabaseId>(hi >> 32);
    }

    constexpr AssetId assetId() const {
        return static_cast<AssetId>((hi >> 8) & kAssetIdMask);
    }

    constexpr FragmentId fragmentId() const {
        return static_cast<FragmentId>(((hi & kFragmentIdHiMask) << kFragmentIdLoBits) | (lo >> kFragmentIdLoShift));
    }

    constexpr std::uint32_t ordinal() const {
        return static_cast<std::uint32_t>((lo >> 16) & kOrdinalMask);
    }

    constexpr ObjectType objectType() const {
        return ObjectType{static_cast<std::uint16_t>(lo & kObjectTypeMask)};
    }

    constexpr IdSpace space() const;

    static PersistentId make(DatabaseId dbId, AssetId aid, FragmentId fid, ObjectType ot, std::uint32_t ord) {
        assert(ord <= kMaxOrdinal && "PersistentId::make ordinal exceeds the kMaxOrdinal policy ceiling");
        assert((aid & ~static_cast<AssetId>(kAssetIdMask)) == 0u && "PersistentId::make assetId exceeds 24-bit space");
        assert((fid & ~static_cast<FragmentId>(kFragmentIdMask)) == 0u && "PersistentId::make fragmentId exceeds 24-bit space");
        const std::uint64_t fragHi = (static_cast<std::uint64_t>(fid) >> kFragmentIdLoBits) & kFragmentIdHiMask;
        const std::uint64_t fragLo = static_cast<std::uint64_t>(fid) & kFragmentIdLoMask;
        const std::uint64_t high =
            (static_cast<std::uint64_t>(dbId) << 32) | ((static_cast<std::uint64_t>(aid) & kAssetIdMask) << 8) | fragHi;
        const std::uint64_t low = (fragLo << kFragmentIdLoShift) | ((static_cast<std::uint64_t>(ord) & kOrdinalMask) << 16) |
                                  (static_cast<std::uint64_t>(ot.value) & kObjectTypeMask);
        return PersistentId{high, low};
    }

    // The same object under another identity triple: ordinal and ObjectType
    // bits copied verbatim. Stored ids are wire bytes, so unlike `make`
    // this does not check the ordinal against the assignment ceiling.
    PersistentId remapped(DatabaseId dbId, AssetId aid, FragmentId fid) const {
        assert((aid & ~static_cast<AssetId>(kAssetIdMask)) == 0u && "PersistentId::remapped assetId exceeds 24-bit space");
        assert((fid & ~static_cast<FragmentId>(kFragmentIdMask)) == 0u &&
               "PersistentId::remapped fragmentId exceeds 24-bit space");
        const std::uint64_t fragHi = (static_cast<std::uint64_t>(fid) >> kFragmentIdLoBits) & kFragmentIdHiMask;
        const std::uint64_t fragLo = static_cast<std::uint64_t>(fid) & kFragmentIdLoMask;
        const std::uint64_t high =
            (static_cast<std::uint64_t>(dbId) << 32) | ((static_cast<std::uint64_t>(aid) & kAssetIdMask) << 8) | fragHi;
        const std::uint64_t low = (fragLo << kFragmentIdLoShift) | (lo & ((kOrdinalMask << 16) | kObjectTypeMask));
        return PersistentId{high, low};
    }
};

static_assert(sizeof(PersistentId) == 16, "PersistentId must be exactly 128 bits");

inline constexpr bool operator==(PersistentId a, PersistentId b) {
    return a.hi == b.hi && a.lo == b.lo;
}

inline constexpr bool operator!=(PersistentId a, PersistentId b) {
    return !(a == b);
}

// The space an id's ordinal indexes into: DatabaseId, AssetId, FragmentId
// and ObjectType, held in the id's own two words. Not an id and never
// stored: neither type converts to the other.

struct IdSpace {
    std::uint64_t hi;
    std::uint64_t lo;

    constexpr IdSpace() :
        hi{0},
        lo{0} {
    }

    // The ordinal bits of `low` are clear - two spaces then compare as one
    // 128-bit equality and `id()` ORs an ordinal into them - so a space
    // carrying one is a defect.
    constexpr explicit IdSpace(std::uint64_t high, std::uint64_t low) :
        hi{high},
        lo{impl::guarded((low & (PersistentId::kOrdinalMask << 16)) == 0u, low)} {
    }

    constexpr DatabaseId databaseId() const {
        return static_cast<DatabaseId>(hi >> 32);
    }

    constexpr AssetId assetId() const {
        return static_cast<AssetId>((hi >> 8) & PersistentId::kAssetIdMask);
    }

    constexpr FragmentId fragmentId() const {
        return static_cast<FragmentId>(((hi & PersistentId::kFragmentIdHiMask) << PersistentId::kFragmentIdLoBits) |
                                       (lo >> PersistentId::kFragmentIdLoShift));
    }

    constexpr ObjectType objectType() const {
        return ObjectType{static_cast<std::uint16_t>(lo & PersistentId::kObjectTypeMask)};
    }

    static constexpr IdSpace make(DatabaseId dbId, AssetId aid, FragmentId fid, ObjectType ot) {
        // assetId and fragmentId within their 24 bits, guarded where each is first read.
        return IdSpace{(static_cast<std::uint64_t>(dbId) << 32) |
                           ((static_cast<std::uint64_t>(
                                 impl::guarded((aid & ~static_cast<AssetId>(PersistentId::kAssetIdMask)) == 0u, aid)) &
                             PersistentId::kAssetIdMask)
                            << 8) |
                           ((static_cast<std::uint64_t>(
                                 impl::guarded((fid & ~static_cast<FragmentId>(PersistentId::kFragmentIdMask)) == 0u, fid)) >>
                             PersistentId::kFragmentIdLoBits) &
                            PersistentId::kFragmentIdHiMask),
                       ((static_cast<std::uint64_t>(fid) & PersistentId::kFragmentIdLoMask) << PersistentId::kFragmentIdLoShift) |
                           (static_cast<std::uint64_t>(ot.value) & PersistentId::kObjectTypeMask)};
    }

    // The id at `ord` in this space; `ord` within the kMaxOrdinal policy ceiling.
    constexpr PersistentId id(std::uint32_t ord) const {
        return PersistentId{
            hi,
            lo | ((static_cast<std::uint64_t>(impl::guarded(ord <= kMaxOrdinal, ord)) & PersistentId::kOrdinalMask) << 16)};
    }

    friend constexpr bool operator==(IdSpace a, IdSpace b) {
        return a.hi == b.hi && a.lo == b.lo;
    }

    friend constexpr bool operator!=(IdSpace a, IdSpace b) {
        return !(a == b);
    }
};

static_assert(sizeof(IdSpace) == 16, "IdSpace must be exactly 128 bits");

constexpr IdSpace PersistentId::space() const {
    return IdSpace{hi, lo & ~(kOrdinalMask << 16)};
}

// Per-field difference of two PersistentIds, for tooling that needs WHICH
// field differs (only databaseId = clean fork; only ordinal = reshuffle).

struct PersistentIdDiff {
    bool databaseId;
    bool assetId;
    bool fragmentId;
    bool ordinal;
    bool objectType;

    constexpr bool any() const {
        return databaseId || assetId || fragmentId || ordinal || objectType;
    }

    constexpr bool onlyDatabaseId() const {
        return databaseId && !assetId && !fragmentId && !ordinal && !objectType;
    }

    constexpr bool onlyOrdinal() const {
        return ordinal && !databaseId && !assetId && !fragmentId && !objectType;
    }
};

inline constexpr PersistentIdDiff diff(PersistentId a, PersistentId b) {
    return PersistentIdDiff{
        a.databaseId() != b.databaseId(),
        a.assetId() != b.assetId(),
        a.fragmentId() != b.fragmentId(),
        a.ordinal() != b.ordinal(),
        a.objectType() != b.objectType(),
    };
}

}  // namespace n2io

namespace std {

// fnv1a64qword over the two packed qwords, finished by murmur3's fmix64 so
// the ordinal reaches the low bits a power-of-two bucket count reads.
template<>
struct hash<n2io::PersistentId> {
    std::size_t operator()(const n2io::PersistentId& id) const noexcept {
        auto h = n2io::fnv1a64qword(reinterpret_cast<const std::uint8_t*>(&id), sizeof(id));
        h ^= h >> 33u;
        h *= 0xFF51AFD7ED558CCDull;
        h ^= h >> 33u;
        h *= 0xC4CEB9FE1A85EC53ull;
        h ^= h >> 33u;
        N2IO_IGNORE_USELESS_CAST_PUSH
        return static_cast<std::size_t>(h);
        N2IO_IGNORE_USELESS_CAST_POP
    }
};

}  // namespace std
