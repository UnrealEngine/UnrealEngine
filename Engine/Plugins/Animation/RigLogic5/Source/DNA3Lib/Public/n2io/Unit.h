// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Flags.h"
#include "n2io/Image.h"
#include "n2io/Macros.h"
#include "n2io/Schema.h"
#include "n2io/TypeDefs.h"
#include "n2io/Utils.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cassert>
#include <cstdint>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// Non-owning, schema-agnostic handle for one IndexTable entry: its image,
// its slot, the overlay bits and a read-only mark. `type`, `id`, `version`,
// `size` and `hash` read the entry's bytes; `status`, `flags` and
// `streamOffset` ask `Residency` by the slot. Default-constructed is invalid
// (`operator bool` false); every accessor on an invalid Unit
// debug-asserts.
class Unit {
public:
    Unit() :
        image(nullptr),
        slotIndex(0u),
        overlayFlags(0u),
        readOnlyHandle(false) {
    }

    // `overlay` bits (e.g. `flags::Unknown`) surface in `flags()` but are
    // never written to the IndexTable; only enumeration stamps them.
    Unit(ResidentImage* image_, std::uint32_t slot_, FlagsType overlay = 0u) :
        image(image_),
        slotIndex(slot_),
        overlayFlags(overlay),
        readOnlyHandle(false) {
    }

    // Read-only copy: reads identical, `setFlags` refuses. Const acquisition
    // paths hand these out so const-ness cannot escalate to an IndexTable
    // write on a mutable backing.
    Unit asReadOnly() const {
        Unit copy = *this;
        copy.readOnlyHandle = true;
        return copy;
    }

    explicit operator bool() const {
        return image != nullptr;
    }

    UnitType type() const {
        return indexAt().type;
    }

    UnitId id() const {
        return indexAt().id;
    }

    VersionType version() const {
        return indexAt().version;
    }

    UnitStatus status() const {
        assert(image != nullptr);
        return image->status(LengthType{slotIndex});
    }

    FlagsType flags() const {
        assert(image != nullptr);
        return image->flags(LengthType{slotIndex}) | overlayFlags;
    }

    // Replace the entry's persistent flags with `bits`. Refuses (false) on
    // non-Mutable backings and on read-only handles. `bits` setting a
    // persistent-REQUIRED bit (none defined - it would author a blob every
    // reader rejects) is a caller defect: debug-assert, false in release.
    // Runtime bits and the declared bits (kDeclaredFlagsMask) are not
    // replaced: `bits`' are ignored and the entry's own kept - library state
    // and the declaration's, not author-settable.
    // Marks no unit - an entry's flags are none of its unit's bytes. A call
    // that changes a bit refreshes the manifest hash over the whole table, as
    // evict does, so the live manifest is coherent after it whatever it was
    // before; a call that changes no bit writes nothing.
    bool setFlags(FlagsType bits) {
        assert(image != nullptr && "n2io::Unit::setFlags on an invalid Unit");
        if (readOnlyHandle) {
            return false;
        }
        if ((bits & kPersistentRequiredMask) != 0u) {
            assert(false && "n2io::Unit::setFlags: no persistent-REQUIRED flag bits are defined");
            return false;
        }
        if ((image->traits() & traits::Mutable) == 0u) {
            return false;
        }
        Index& entry = indexTableOf(image)->indices[slotIndex];
        // The entry's current runtime and declared bits survive the
        // rewrite: wholesale replacement would wipe a pending Dirty mark and
        // hide stale-hash state from `clean`, or override the declaration.
        const FlagsType preserved = entry.flags & (kRuntimeFlagsMask | kDeclaredFlagsMask);
        const FlagsType stated = (bits & kPersistentMask & ~kDeclaredFlagsMask) | preserved;
        if (stated != entry.flags) {
            entry.flags = stated;
            impl::refreshManifestHash(image);
        }
        return true;
    }

    // Payload byte size; stable across residency state.
    SizeType size() const {
        return indexAt().size;
    }

    // Where the unit's bytes start in the stream its image was loaded from,
    // in bytes from that stream's first, wherever a host's buffer holds it
    // and whatever follows it: on a ReadOnly backing the first byte viewed,
    // on a Streaming one its source's first, at the place a fetch reads,
    // Ready or not, whatever filter the init took. 0, the header's place and
    // never a unit's, where the image holds no place for the unit: on a
    // Mutable backing, whose load lays the units out anew and whose edits
    // move them, and for a null entry of a ReadOnly view, which no gated
    // stream holds. A ReadOnly view made over another image's manifest, as
    // over a streaming image's, answers that image's own offsets, no place
    // in a stream where its init took a filter. Any other value is where a
    // host that cuts the saved stream finds the unit's bytes:
    // [streamOffset(), streamOffset() + size()). The place is in the whole
    // stream, never in a part of it: the units one filter selects keep the
    // places the stream gives them, neither from 0 nor adjacent, and the
    // header, the manifest and the padding belong to no unit. Inside the stream where the IndexTable gate
    // passed it: a Streaming init runs the gate itself, a ReadOnly view's
    // loader ahead of the view.
    AbsOffType streamOffset() const {
        assert(image != nullptr);
        return image->streamOffset(LengthType{slotIndex});
    }

    // Content hash: tooling metadata, ignored at runtime.
    HashType hash() const {
        return indexAt().hash;
    }

private:
    const Index& indexAt() const {
        assert(image != nullptr);
        // indexTableOf(const Image*) reads through the const `Image::get`
        // overload: the non-const one returns nullptr on ReadOnly backings
        // (mutation tripwire).
        return indexTableOf(const_cast<const ResidentImage*>(image))->indices[slotIndex];
    }

    ResidentImage* image;
    std::uint32_t slotIndex;
    FlagsType overlayFlags;
    bool readOnlyHandle;
};

// Sink for Image-level Unit enumeration: `visit` fires once per kept Unit;
// return `true` to keep walking, `false` to short-circuit. The walk holds
// the image's index table across the visit, so a visit calls nothing that
// may move it: no structural verb - none that advances the image's
// generation, applied or not - and no init of a Streaming backing, whose
// fetch and evict move nothing. A Debug build asserts it of what moved.
N2IO_IGNORE_WEAK_VTABLES_PUSH
class Enumerator {
public:
    virtual ~Enumerator() = default;
    virtual bool visit(Unit unit) = 0;
};
N2IO_IGNORE_WEAK_VTABLES_POP

}  // namespace n2io
