// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Macros.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cassert>
#include <cstdint>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

namespace impl {

// The arm of `guarded` a broken precondition takes; deliberately not constexpr.
template<typename T>
inline T trippedGuard(bool holds, T value) {
    assert(holds);
    static_cast<void>(holds);
    return value;
}

// `value` behind a guard on the precondition `holds`, in the one expression
// a C++11 constexpr body is: a constant evaluation that trips it is
// ill-formed, a Debug run aborts, a Release run returns `value`.
template<typename T>
constexpr T guarded(bool holds, T value) {
    return holds ? value : trippedGuard(holds, value);
}

}  // namespace impl

// Absolute byte offset into an Image's backing buffer; 64-bit so an Image
// can exceed 4 GiB without a wire-format change.
using AbsOffType = std::uint64_t;

// Self-relative byte offset (Array<T> / Pointer<T>::relOffset, resolved as
// `this + relOffset`). A stored offset is never negative - a target lies
// past its header inside the unit; the signedness serves the shift
// arithmetic (OffsetShifter's deltas). 64-bit so one Pointer/Array can span
// the full image extent.
using RelOffType = std::int64_t;

using LengthType = std::uint64_t;
using SizeType = std::uint64_t;
using VersionType = std::uint32_t;
using VersionComponentType = std::uint16_t;

using UnitType = std::uint32_t;
using UnitId = std::uint32_t;

// The largest unit id.
constexpr UnitId kLastUnitId = 0xFFFFFFFFu;

// A unit's position, held or not. `version` is the UnitVersion of a
// resident unit; for a unit to insert it is the fileVersion its
// declaration is resolved against (onUnitsMissing), the coordinate the
// inserter is given rather than the one it resolves.
struct UnitKey {
    UnitType type;
    VersionType version;
    UnitId id;
};

inline bool operator==(const UnitKey& a, const UnitKey& b) {
    return a.type == b.type && a.version == b.version && a.id == b.id;
}

inline bool operator<(const UnitKey& a, const UnitKey& b) {
    if (a.type != b.type) {
        return a.type < b.type;
    }
    if (a.version != b.version) {
        return a.version < b.version;
    }
    return a.id < b.id;
}

// The keys first..last in UnitKey order, both ends inclusive; first > last
// holds no key.
struct UnitKeyRange {
    UnitKey first;
    UnitKey last;
};

inline UnitKeyRange everyUnitKey() {
    return UnitKeyRange{UnitKey{0u, 0u, 0u}, UnitKey{0xFFFFFFFFu, 0xFFFFFFFFu, kLastUnitId}};
}

// Database identity: a database groups assets sharing one structural rig;
// cross-asset operations and shared fragments are meaningful only within
// it. Supplied explicitly at Fragment construction (like AssetId /
// FragmentId) - the engine treats it as opaque, never deriving or verifying
// it; the authoring convention is `databaseIdOf(databaseName)`. Stamped
// into `ImageHeader::databaseId` and every PersistentId assigned under the
// fragment; the aggregator refuses to mix databases.
using DatabaseId = std::uint32_t;

// Asset / Fragment namespacing of Units inside an aggregated Image; 0 is
// the single-asset / single-fragment default. Index entry widths -
// PersistentId packs the same identity into 24 bits each.
using AssetId = std::uint32_t;
using FragmentId = std::uint32_t;

// Per-Unit content hash (`Index::hash`): FNV-1a 64.
using HashType = std::uint64_t;

// Per-Unit flag bits (`Index::flags`).
using FlagsType = std::uint32_t;

}  // namespace n2io
