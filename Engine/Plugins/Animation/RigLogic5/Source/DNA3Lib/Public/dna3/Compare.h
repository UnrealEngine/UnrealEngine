// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/DNA.h"
#include "dna3/Defs.h"
#include "dna3/Fragment.h"
#include "dna3/Introspect.h"
#include "dna3/Types.h"

#include <n2io/Columns.h>
#include <n2io/Flags.h>
#include <n2io/Macros.h>
#include <n2io/Manifest.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>
#include <n2io/Types.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace dna3 {

namespace impl {

enum class UnitCompare : std::uint8_t {
    Bytes,
    HashOrBytes
};

// Whether two resident units, each named by its index entry and its own
// first byte - what `Image::get(offset)` answers, never the image's base -
// are equal. Bytes: sizes equal and the payloads equal,
// no hash and no flag read. HashOrBytes: where both stored hashes are set
// and neither entry is Dirty, sizes and hashes equal with no payload read,
// else as Bytes - as exact as the caller's load made the stored hashes.
inline bool unitsEqual(const n2io::Index& aIdx,
                       const char* aUnit,
                       const n2io::Index& bIdx,
                       const char* bUnit,
                       UnitCompare compare) {
    if (aIdx.size != bIdx.size) {
        return false;
    }
    const bool hashesTrusted = compare == UnitCompare::HashOrBytes && aIdx.hash != 0u && bIdx.hash != 0u &&
                               (aIdx.flags & n2io::flags::Dirty) == 0u && (bIdx.flags & n2io::flags::Dirty) == 0u;
    if (hashesTrusted) {
        return aIdx.hash == bIdx.hash;
    }
    N2IO_IGNORE_USELESS_CAST_PUSH
    const auto size = static_cast<std::size_t>(aIdx.size);
    N2IO_IGNORE_USELESS_CAST_POP
    return std::memcmp(aUnit, bUnit, size) == 0;
}

}  // namespace impl

// Defaults are bit-exact / positional; a matched pair of equal units is
// taken as Equal without a body walk (unitBodyPolicy = WalkAll for a
// field-by-field walk regardless). Equal units hold the same bytes, the
// stored hashes of two clean units taken for their bytes: `Index.hash`
// describes a unit's bytes only while the unit is clean - SAVE populates
// it (a fresh authored fragment leaves it 0) and every in-memory write
// marks the unit Dirty, leaving it stale -, and either side untrusted is
// compared by its bytes. The trust is the caller's: a load that gates no
// hash gives a clean unit under whatever hash its file stored, and two
// such units under one hash answer equal whatever they hold.
struct DiffConfig {
    //   BitExact   - raw bits (NaN payloads / signed zero differ).
    //   AbsEpsilon - |a - b| <= epsilon.
    //   RelEpsilon - |a - b| <= epsilon * max(|a|, |b|).
    enum FloatCompare : std::uint8_t {
        BitExact,
        AbsEpsilon,
        RelEpsilon
    };
    FloatCompare floatCompare;
    float epsilon;

    // Array<n2io::PersistentId> matching:
    //   Positional - element i in A against element i in B.
    //   ByPidValue - same PID at different slots reads as an
    //                identity-preserving reshuffle (e.g. after compact).
    enum SlotMapMatch : std::uint8_t {
        Positional,
        ByPidValue
    };
    SlotMapMatch slotMapMatch;

    // Body walk of matched equal units (asked only under BitExact +
    // Positional):
    //   SkipHashEqual - onUnitBegin(Both) / onUnitBodySkipped /
    //                   onUnitEnd(Equal), no field events.
    //   WalkAll       - always walk the body, for consumers that render
    //                   every leaf.
    enum UnitBodyPolicy : std::uint8_t {
        SkipHashEqual,
        WalkAll
    };
    UnitBodyPolicy unitBodyPolicy;

    // Scratch for PID-set sorting under ByPidValue and fragment-key
    // collection; nullptr = default resource.
    MemoryResource* scratchMemRes;

    constexpr DiffConfig() :
        floatCompare{BitExact},
        epsilon{0.0f},
        slotMapMatch{Positional},
        unitBodyPolicy{SkipHashEqual},
        scratchMemRes{nullptr} {
    }
};

// SAX-style receiver for `compare()`. Two orthogonal facts ride the event
// stream, each on the event where it is exactly knowable in one pass:
// PRESENCE (which sides hold the item) on fragment / unit / field /
// array-index begin events, VERDICT (equivalence under cfg) on fragment /
// unit / field / array end events as the closed subtree's aggregate,
// and on leaf events for the leaf itself; table framing carries neither
// and array begin carries the two lengths instead. No placeholder
// results, no path strings allocated; every callback defaults to no-op.
// For a single-image traversal use `dna3::introspect()`, not a self-diff.
class DNA3API_TYPE DiffVisitor {
public:
    // One-sided subtrees walk in full with the absent side reported as
    // default-constructed values.
    enum class Presence : std::uint8_t {
        Both,
        OnlyInA,
        OnlyInB,
    };

    // A one-sided subtree is always Different.
    enum class Verdict : std::uint8_t {
        Equal,
        Different,
    };

    DNA3API_MEMBER virtual ~DiffVisitor();

    // Once at the start. Cross-database compare proceeds; PersistentId
    // leaves carry a decomposed diff so "only databaseId differs" is
    // distinguishable from semantic change.
    virtual void onHeader(n2io::DatabaseId /*aDb*/, n2io::DatabaseId /*bDb*/) {
    }

    virtual void onFragmentBegin(Presence /*presence*/, n2io::AssetId /*aid*/, n2io::FragmentId /*fid*/) {
    }

    virtual void onFragmentEnd(Verdict /*verdict*/) {
    }

    // A Both pair stored at two versions has no pairable field layout: its
    // bodies stay unwalked, no body event fires and the unit is Different
    // by construction - the frame carries both versions so a sink can tell
    // that from a differing body. A one-sided unit's absent side reads 0.
    virtual void onUnitBegin(Presence /*presence*/,
                             n2io::UnitType /*type*/,
                             n2io::UnitId /*id*/,
                             n2io::VersionType /*aVersion*/,
                             n2io::VersionType /*bVersion*/) {
    }

    virtual void onUnitEnd(Verdict /*verdict*/) {
    }

    // Keyed units frame their table with the UnitDef label and the
    // ObjectType it assigns - the same events the introspection walk
    // delivers.
    virtual void onTableBegin(const char* /*label*/, n2io::ObjectType /*objectType*/) {
    }

    virtual void onTableEnd() {
    }

    // Replaces the body walk under SkipHashEqual for a pair proven
    // byte-equal, so the following onUnitEnd carries Equal. Expand lazily
    // via the per-unit compare() overload with WalkAll.
    virtual void onUnitBodySkipped(n2io::UnitType /*type*/, n2io::UnitId /*id*/) {
    }

    // `name` lives through the matching onFieldEnd(). `leafType` and
    // `semantic` are the begin-time schema facts FieldVisitor::onFieldBegin
    // carries (containers report their element's tag), so a renderer can
    // be picked before any value event.
    virtual void onFieldBegin(Presence /*presence*/,
                              const char* /*name*/,
                              n2io::TypeTag /*leafType*/,
                              n2io::FieldSemantic /*semantic*/,
                              n2io::RefFlags /*flags*/) {
    }

    virtual void onFieldEnd(Verdict /*verdict*/) {
    }

    // For a field whose leaf type is a described wire enum; values still
    // arrive raw (onU8 / onScalarBytes).
    virtual void onFieldEnum(const n2io::EnumMetadata& /*metadata*/) {
    }

    // Lengths upfront so containers can be sized before elements stream
    // in; then `onArrayIndex(presence, i)` per element. The end verdict
    // aggregates the elements AND the length pairing.
    virtual void onArrayBegin(n2io::LengthType /*lenA*/, n2io::LengthType /*lenB*/) {
    }

    virtual void onArrayEnd(Verdict /*verdict*/) {
    }

    // Both within the paired range (Positional) or for a value-matched
    // pair (ByPidValue); OnlyIn{A|B} for tails / unmatched. Under
    // ByPidValue `index` is the emission position in [0, lenA + lenB), not
    // a source slot: the same identity may sit at different slots.
    virtual void onArrayIndex(Presence /*presence*/, n2io::LengthType /*index*/) {
    }

    // Typed leaves; schema-defined types beyond these land in
    // `onScalarBytes`.
    virtual void onFloat(Verdict /*verdict*/, float /*a*/, float /*b*/) {
    }

    virtual void onU32(Verdict /*verdict*/, std::uint32_t /*a*/, std::uint32_t /*b*/) {
    }

    virtual void onU64(Verdict /*verdict*/, std::uint64_t /*a*/, std::uint64_t /*b*/) {
    }

    virtual void onU16(Verdict /*verdict*/, std::uint16_t /*a*/, std::uint16_t /*b*/) {
    }

    virtual void onU8(Verdict /*verdict*/, std::uint8_t /*a*/, std::uint8_t /*b*/) {
    }

    virtual void onObjectType(Verdict /*verdict*/, n2io::ObjectType /*a*/, n2io::ObjectType /*b*/) {
    }

    // `fieldDiff` says WHICH bit-fields differ; Equal implies
    // fieldDiff.any() == false.
    virtual void onPersistentId(Verdict /*verdict*/,
                                n2io::PersistentId /*a*/,
                                n2io::PersistentId /*b*/,
                                n2io::PersistentIdDiff /*fieldDiff*/) {
    }

    // Leaves without a typed overload (schema-defined enums, byte buffers);
    // consumers reinterpret from the surrounding field-name context. On a
    // one-sided event the absent side's pointer is null.
    virtual void onScalarBytes(Verdict /*verdict*/, const void* /*aBytes*/, const void* /*bBytes*/, std::size_t /*bytes*/) {
    }
};

// Lockstep walk over two DNAs: onHeader once; the union of (assetId,
// fragmentId) tuples framed by onFragmentBegin/End; within each fragment (a
// one-sided fragment's units all walk OnlyIn{A|B}) the union of (type, id)
// pairs framed by onUnitBegin/End; then fields via the schema's
// descriptors, leaf events per primitive.
//
// Floats and PersistentId arrays follow cfg; every other scalar is
// bit-exact. Stateless beyond `sink`/`cfg`; a null `cfg` is the default
// DiffConfig. A null sink is a refused call, NullArgument, no events
// fired. Returns Ok, or UnitNotResident with `data` = units
// skipped for non-residency (never auto-fetched).
DNA3API Result compare(const DNA& a, const DNA& b, DiffVisitor* sink, const DiffConfig* cfg = nullptr);

// The union of the two partitions' (type, id) pairs, walked like one
// shared fragment of the whole-DNA walk; no fragment framing events.
DNA3API Result compare(const Fragment& a, const Fragment& b, DiffVisitor* sink, const DiffConfig* cfg = nullptr);

// One (type, id) unit of A against the same unit of B; no fragment
// framing events. Supports lazy diffing: badge the overview from per-unit
// `n2io::Unit::hash()` (no payload access), field-walk only the unit the
// consumer expands.
//
// Never auto-fetches. UnitNotFound when neither side has the unit,
// UnitNotResident when a present side's payload is not resident; no
// events fire on either failure.
DNA3API Result compare(const Fragment& a,
                       const Fragment& b,
                       n2io::UnitType type,
                       n2io::UnitId id,
                       DiffVisitor* sink,
                       const DiffConfig* cfg = nullptr);

// Extension schemas compare through the author tier
// (`dna3::ext::compare<TSchema>`); authors expose a concrete function from
// their .cpp, consumers never name the schema.

}  // namespace dna3
