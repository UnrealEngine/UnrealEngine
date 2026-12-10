// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Defs.h"
#include "n2io/Flags.h"
#include "n2io/Image.h"
#include "n2io/Macros.h"
#include "n2io/PersistentId.h"
#include "n2io/TypeDefs.h"
#include "n2io/Types.h"
#include "n2io/Utils.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <limits>
#include <type_traits>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// "No slot-map binding": offset 0 is always the image header, never an
// Array<T>.
static constexpr AbsOffType kNoSlotMapOffset = 0;

namespace impl {

// A backing that is neither Mutable nor Reloadable never relocates bytes or
// advances a generation, so handles over it skip the generation() virtual
// entirely: the ctor captures 0 without a hop and valid() is always true.
// Decided through the non-virtual traitsCached() - the read-hot path.
inline bool immutable(const ResidentImage* image) {
    return image != nullptr && (image->traitsCached() & (traits::Mutable | traits::Reloadable)) == 0u;
}

inline std::uint64_t captureGeneration(const ResidentImage* image) {
    if (image == nullptr || immutable(image)) {
        return 0u;
    }
    return image->generation();
}

// Dirty-marking bridge shared by the read and write specializations: the
// `const ResidentImage*` overload compiles to nothing instead of requiring a
// const `dirty` on the Image interface. Consumer libraries call this from
// their own mutation seams - keep the signature stable.
inline void markDirty(ResidentImage* image, AbsOffType someOffset) {
    if (image != nullptr) {
        image->dirty(someOffset);
    }
}

inline void markDirty(const ResidentImage*, AbsOffType) {
}

// The space of a keyed table under the image's identity triple: the one
// value a keyed lookup, the slot-map maintenance and the adopt bound
// compare against `PersistentId::space()`. An id outside it travels with
// its slot; the table's directory never maps it.
inline IdSpace captureSpace(const Image* image, ObjectType objectType) {
    if (image == nullptr) {
        return IdSpace{};
    }
    return IdSpace::make(image->databaseId(), image->assetId(), image->fragmentId(), objectType);
}

// A backing that advances no generation answers null without a virtual
// call.
inline const UnitGeneration* captureUnitGenerationCell(const ResidentImage* image, AbsOffType offset) {
    return image != nullptr && !immutable(image) ? image->unitGenerationCell(offset) : nullptr;
}

// The value a handle compares its cell against.
inline std::uint64_t captureUnitGeneration(const UnitGeneration* unitGenCell) {
    return unitGenCell != nullptr ? unitGenCell->generation : 0u;
}

// Whether the bytes [from, to) lie outside every edit of `cell` newer than
// the generation `captured`. Every advance leaves an entry stamped with the
// new generation (a push, a same-scope widening, a merge keeping the
// younger stamp, a fold), so an advanced cell always holds an entry newer
// than the capture; finding none would mean the frontier lost an edit, and
// the answer is no rather than a range it does not have.
inline bool outsideAdvances(const UnitGeneration& cell, std::uint64_t captured, AbsOffType from, AbsOffType to) {
    AbsOffType missedFrom = std::numeric_limits<AbsOffType>::max();
    AbsOffType missedTo = 0u;
    bool missed = false;
    for (std::uint32_t i = 0u; i < cell.numAdvances; ++i) {
        if (cell.frontier[i].generation > captured) {
            missed = true;
            missedFrom = std::min(missedFrom, cell.frontier[i].from);
            missedTo = std::max(missedTo, cell.frontier[i].to);
        }
    }
    return missed && (to <= missedFrom || from >= missedTo);
}

// What a CacheGate decided at its first capture: that it did (Checked),
// and for the image lifetime (Immutable).
enum class CacheFlag : std::uint8_t {
    None = 0,
    Checked = 1u << 0,
    Immutable = 1u << 1,
};

constexpr CacheFlag operator|(CacheFlag a, CacheFlag b) {
    return static_cast<CacheFlag>(static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
}

constexpr bool operator&(CacheFlag a, CacheFlag b) {
    return (static_cast<std::uint8_t>(a) & static_cast<std::uint8_t>(b)) != 0u;
}

// What a cache of a handle captured, and the verdict made from it on every
// read the cache serves - the one key of the data cache and of the page
// cache. Over a backing that is not immutable the capture stands while a
// generation cell does - the image's own over a Mutable backing, else the
// cell of the unit that holds the cached bytes, whatever cell the handle
// itself gates on; where there is no such cell nothing is kept. The flags
// lie behind the pointer, where a 32-bit host pads. Every member is
// force-inlined, measured: left to its heuristics gcc-11 calls `capture`
// and stops inlining the resolve that holds it.
struct CacheGate {
    const std::uint64_t* genCell = nullptr;
    CacheFlag flags = CacheFlag::None;
    std::uint64_t gen = 0;

    // What was captured under this key is current.
    N2IO_FORCE_INLINE bool valid() const {
        if (flags & CacheFlag::Immutable) {
            return true;
        }
        return genCell != nullptr && *genCell == gen;
    }

    // Captures for the bytes at `offset`, which the caller just resolved;
    // false where they must not be kept.
    N2IO_FORCE_INLINE bool capture(const ResidentImage* image, AbsOffType offset) {
        if (!(flags & CacheFlag::Checked)) {
            if (immutable(image)) {
                flags = CacheFlag::Checked | CacheFlag::Immutable;
                return true;
            }
            flags = CacheFlag::Checked;
            genCell = captureCacheCell(image, offset);
        }
        if (genCell == nullptr) {
            return flags & CacheFlag::Immutable;
        }
        gen = *genCell;
        return true;
    }

    // The handle's own edit moved what was captured: decide again.
    N2IO_FORCE_INLINE void reset() {
        genCell = nullptr;
        flags = CacheFlag::None;
    }

    // The cell a capture of the bytes at `offset` stands under, of a
    // backing that is not immutable; null where it has none.
    N2IO_FORCE_INLINE static const std::uint64_t* captureCacheCell(const ResidentImage* image, AbsOffType offset) {
        if ((image->traitsCached() & traits::Mutable) != 0u) {
            return image->generationCell();
        }
        const UnitGeneration* const cell = captureUnitGenerationCell(image, offset);
        return cell != nullptr ? &cell->generation : nullptr;
    }
};

// Absolute offset of element `i` of the Array whose control struct lies at
// `arrayOffset`.
template<typename TElement>
AbsOffType elementOffset(AbsOffType arrayOffset, const Array<TElement>& array, LengthType i) {
    N2IO_IGNORE_USELESS_CAST_PUSH
    return arrayOffset + static_cast<AbsOffType>(array.offset()) + static_cast<AbsOffType>(i) * sizeof(TElement);
    N2IO_IGNORE_USELESS_CAST_POP
}

// What a scalar column's data cache holds: the payload of its resident Array.
template<typename T>
struct CachedSpan {
    T* base;
    LengthType length;

    static CachedSpan of(const char* header) {
        const auto* array = reinterpret_cast<const Array<typename std::remove_const<T>::type>*>(header);
        return {const_cast<T*>(array->data()), array->length()};
    }
};

// What a handle that addresses its elements from its Array's control struct
// caches: the resident `TArray` itself.
template<typename TArray>
struct CachedHeader {
    const TArray* array;

    static CachedHeader of(const char* header) {
        return {reinterpret_cast<const TArray*>(header)};
    }
};

// Per-handle cache of what a resolve of the handle's Array yields.
template<typename TCached>
struct DataCache {
    CacheGate key;
    TCached resolved = {};

    // `resolved` is current.
    N2IO_FORCE_INLINE bool valid() const {
        return key.valid();
    }

    // `offset`: the Array whose resolve yielded `value`.
    N2IO_FORCE_INLINE void capture(const ResidentImage* image, AbsOffType offset, TCached value) {
        if (key.capture(image, offset)) {
            resolved = value;
        }
    }

    // A child's cache taken from a current outer's key and the resident
    // inner `header`: the header lies inside the outer payload that key
    // covers, so the child reads without a resolve of its own under the
    // outer's generation check. An outer that is not current seeds nothing
    // and `header` is not read: it may lie anywhere once the outer moved.
    template<typename TOuterCached>
    N2IO_FORCE_INLINE void seed(const char* header, const DataCache<TOuterCached>& outer) {
        if (outer.valid()) {
            resolved = TCached::of(header);
            key = outer.key;
        }
    }

    N2IO_FORCE_INLINE void reset() {
        key.reset();
    }
};

}  // namespace impl

// Handle contract (every Buffer specialization, OptionalProxy, entry
// Proxies).
//
// Construction through a MUTABLE view marks the owning unit Dirty; this
// over-marks a mutable handle used only for reads, so take the const
// accessor when the intent is read-only.
//
// A handle stores the ABSOLUTE offset of its array's control struct and
// resolves the payload from it - again whenever the generation its caches
// hold under has advanced - so byte-store reallocation and in-unit payload
// shifts are invisible through it. Every handle
// gates on its unit's PER-UNIT generation: a handle
// whose bound bytes (a Buffer's control header at any depth, an
// OptionalProxy's Pointer slot, a Proxy's payload-resident record) lie
// entirely outside the advances since its capture stays valid and
// re-captures, one inside refuses - the range
// being the exact minimum and maximum of the advances since the capture,
// remembered as the unit's frontier, kFrontierDepth deep, merged
// conservatively on overflow.
//
// On mismatch the handle self-invalidates: `length()` -> 0, `data()` ->
// nullptr, `operator bool()` -> false (`if (buf)` is the idiomatic check),
// `operator[]` debug-asserts (release UB). `valid()` covers THIS handle's
// binding, NOT pointers taken from it: never cache `data()`, re-fetch
// through the handle each use.
//
// A handle's own mutation (`resize`, `insert`, `OptionalProxy::allocate`,
// ...) refreshes ITS captured generations, and a Buffer operation's handle
// follows its header to the result's target, so this handle stays usable
// whatever the edit moved. The cross-unit `move` / `copy` overloads are the
// deliberate exception.
//
// A handle is used by one thread at a time: a read through it writes on a
// const path - the data cache and a keyed handle's page cache on a read
// they miss, whatever the backing, and over a mutable backing the gate's
// re-capture. Threads reading at once each use a copy of their own:
// same-type copies carry an independent cache; cross-cv / type conversions
// start cold. A handle carried across a hand-over of its image goes with
// it and judges its staleness on the thread that reads it then.
//
// Do not retain a handle across operations that may mutate the image
// structurally; re-acquire it, e.g. per loop iteration:
//
//     for (LengthType i = 0; i < N; ++i) {
//         auto n = frag->getJointNames(0)[i];   // fresh per iteration
//         n.resize(4);
//     }

template<typename T, typename U>
struct IsCompatible {
    static constexpr bool value = std::is_same<typename std::remove_cv<T>::type, typename std::remove_cv<U>::type>::value &&
                                  (std::is_const<typename std::remove_reference<T>::type>::value ||
                                   !std::is_const<typename std::remove_reference<U>::type>::value);
};

template<typename T>
class Buffer;

template<typename T, typename Enable = void>
class Proxy;

// What a handle captured of the image's generations, and the verdict
// made from it on every access: the per-unit verdict when a cell was
// captured (a backing that keeps cells, an offset inside a unit), else the
// global compare. One rule for every handle - a Buffer at any depth, an
// OptionalProxy, an entry Proxy: it stays valid while no advance since its
// capture covers its bound bytes. A handle acquired through a
// parent handle (`outer[i]`, a Pointer slot of a Buffer<OptionalProxy>)
// lies in the parent's unit and takes the parent's cell instead of
// looking its own up, and captures no global generation while it has a
// cell: the gate's capture and verdict never hop through a virtual.
// A handle's own applied edit `recapture`s; a cross-unit form re-captures
// both handles only when the target is this same array (the reorder).
// Debug cross-check: when the per-unit verdict claims VALID, the cell
// re-derived for this offset must be the same cell - a byte-shift path that
// forgot nextUnitGenerations would otherwise let a handle validate over a
// relocated unit, and a child handed a cell from another unit would
// validate against the wrong frontier. A keyed handle's slot map is held
// to that cell too: its two headers are bound as one interval of one unit,
// gap included, deliberately - an edit landing only there refuses the handle.
class GenerationGate {
public:
    GenerationGate() = default;

    GenerationGate(const ResidentImage* image, AbsOffType offset) :
        GenerationGate{ofCell(image, impl::captureUnitGenerationCell(image, offset))} {
    }

    GenerationGate(const ResidentImage* image, const GenerationGate& parent) :
        GenerationGate{ofCell(image, parent.unitGenCell)} {
    }

    // Through `parent` - read here, never kept - or by `offset` without one.
    GenerationGate(const ResidentImage* image, AbsOffType offset, const GenerationGate* parent) :
        GenerationGate{parent != nullptr ? GenerationGate{image, *parent} : GenerationGate{image, offset}} {
    }

    // The capture of every form that looks no cell up.
    static GenerationGate ofCell(const ResidentImage* image, const UnitGeneration* cell) {
        GenerationGate gate;
        gate.unitGenCell = cell;
        gate.generation = cell != nullptr ? std::uint64_t{0} : impl::captureGeneration(image);
        gate.unitGen = impl::captureUnitGeneration(cell);
        return gate;
    }

    bool valid(const ResidentImage* image, AbsOffType offset, SizeType extent) const {
        return valid(image, offset, extent, kNoSlotMapOffset);
    }

    bool valid(const ResidentImage* image, AbsOffType offset, SizeType extent, AbsOffType slotMapOffset) const {
        if (image == nullptr) {
            return false;
        }
        if (impl::immutable(image)) {
            return true;
        }
        if (unitGenCell != nullptr) {
            if (unitGenCell->generation != unitGen && !validAfterAdvance(offset, extent, slotMapOffset)) {
                return false;
            }
            assert(image->unitGenerationCell(offset) == unitGenCell &&
                   "per-unit generation claims valid but the unit no longer covers this offset - "
                   "a byte-shift path missed nextUnitGenerations");
            assert((slotMapOffset == kNoSlotMapOffset || image->unitGenerationCell(slotMapOffset) == unitGenCell) &&
                   "a keyed handle's slot map lies outside its unit");
            return true;
        }
        return image->generation() == generation;
    }

    void recapture(const ResidentImage* image) {
        generation = image->generation();
        unitGen = impl::captureUnitGeneration(unitGenCell);
    }

    // Both gates of one cross-handle edit; a null `other` is a defect.
    void recapture(const ResidentImage* image, GenerationGate* other) {
        assert(other != nullptr && "GenerationGate::recapture with a null other");
        recapture(image);
        other->recapture(image);
    }

private:
    // Reached once per advance, never per access; re-captures on a pass.
    bool validAfterAdvance(AbsOffType offset, SizeType extent, AbsOffType slotMapOffset) const {
        if (!outsideAdvance(offset, extent, slotMapOffset, *unitGenCell, unitGen)) {
            return false;
        }
        unitGen = unitGenCell->generation;
        return true;
    }

    // The bound bytes, the slot map's header with them, checked against
    // the frontier. Out of line so `valid` stays within the inliner's budget
    // inside every keyed lookup; static over the gate's state by value
    // because an out-of-line call on `this` holds the gate, and the handle
    // around it, in memory across every access of the caller.
    N2IO_NO_INLINE static bool outsideAdvance(AbsOffType offset,
                                              SizeType extent,
                                              AbsOffType slotMapOffset,
                                              const UnitGeneration& unitGenCell_,
                                              std::uint64_t unitGen_) {
        AbsOffType from = offset;
        AbsOffType to = offset + extent;
        if (slotMapOffset != kNoSlotMapOffset) {
            const AbsOffType slotMapExtent = sizeof(Array<Array<LengthType>>);
            from = std::min(from, slotMapOffset);
            to = std::max(to, slotMapOffset + slotMapExtent);
        }
        return impl::outsideAdvances(unitGenCell_, unitGen_, from, to);
    }

    std::uint64_t generation{0u};
    const UnitGeneration* unitGenCell{nullptr};
    mutable std::uint64_t unitGen{0u};
};

namespace impl {

// A root handle of the unit `cell` serves, built from (image, offsets...)
// through the unit's gate. Over no cell the gate is empty and the handle
// captures the global generation itself, once.
// Force-inlined, measured: left to its heuristics gcc-11 calls it on every
// acquisition.
template<class THandle, class TImage, class... TOffsets>
N2IO_FORCE_INLINE THandle handleThroughCell(const UnitGeneration* cell, TImage image, TOffsets... offsets) {
    const GenerationGate unit = cell != nullptr ? GenerationGate::ofCell(image, cell) : GenerationGate{};
    return THandle(image, offsets..., &unit);
}

}  // namespace impl

// API counterpart of a wire `Pointer<T>`: a typed view onto a target that
// may be present or absent, so `Pointer<T>` never leaks publicly. Fully
// generic, unlike the per-target `Proxy<T>`. Binds the Pointer slot, not
// the target: the target is re-resolved through the slot on every access.
template<typename T>
class OptionalProxy {
public:
    using NonConstT = typename std::remove_const<T>::type;
    using TImage = typename std::conditional<std::is_const<T>::value, const ResidentImage*, ResidentImage*>::type;

    OptionalProxy() :
        image{nullptr},
        pointerOffset{},
        gate{} {
    }

    OptionalProxy(TImage image_, AbsOffType pointerOffset_, const GenerationGate* parent = nullptr) :
        image{image_},
        pointerOffset{pointerOffset_},
        gate{image_, pointerOffset_, parent} {
        impl::markDirty(image, pointerOffset);
    }

    bool valid() const {
        return gate.valid(image, pointerOffset, sizeof(Pointer<NonConstT>));
    }

    // Present (non-null target)?
    explicit operator bool() const {
        const auto* p = resolve();
        return p != nullptr && !p->isNull();
    }

    // Asserts on null. A const handle yields a const target: the const
    // propagates into what the handle hands out, as for Buffer.
    T& operator*() {
        assert(valid() && "OptionalProxy::operator*() on stale handle - re-acquire after structural mutation");
        assert(static_cast<bool>(*this) && "OptionalProxy::operator*() on null");
        auto* p = const_cast<Pointer<NonConstT>*>(resolve());
        N2IO_ASSUME_TRUE(p != nullptr);
        NonConstT* target = p->get();
        N2IO_ASSUME_TRUE(target != nullptr);
        return *reinterpret_cast<T*>(target);
    }

    const T& operator*() const {
        assert(valid() && "OptionalProxy::operator*() on stale handle - re-acquire after structural mutation");
        assert(static_cast<bool>(*this) && "OptionalProxy::operator*() on null");
        const auto* p = resolve();
        N2IO_ASSUME_TRUE(p != nullptr);
        const NonConstT* target = p->get();
        N2IO_ASSUME_TRUE(target != nullptr);
        return *reinterpret_cast<const T*>(target);
    }

    T* operator->() {
        return &operator*();
    }

    const T* operator->() const {
        return &operator*();
    }

    // Allocate a sizeof(T) target through `Image::allocate`; idempotent
    // (returns the existing target). nullptr when the backing refuses
    // mutable access or cannot grow - callers check before dereferencing.
    // Mutators are SFINAE-disabled on const T.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, T*>::type allocate() {
        assert(valid() && "OptionalProxy::allocate on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return nullptr;
        }
        if (impl::immutable(image)) {
            return nullptr;
        }
        auto* p = reinterpret_cast<Pointer<NonConstT>*>(image->get(pointerOffset));
        if (!p->isNull()) {
            return reinterpret_cast<T*>(p->get());
        }
        if (!image->allocate(pointerOffset, sizeof(NonConstT)).applied) {
            return nullptr;
        }
        gate.recapture(image);
        return reinterpret_cast<T*>(reinterpret_cast<Pointer<NonConstT>*>(image->get(pointerOffset))->get());
    }

    // true: the Pointer is null afterwards - its target subtree reclaimed
    // canonically (`Image::deallocate`), or, where no installed dispatcher
    // claims the owning unit, the field nulled alone and the orphan left
    // for a compact under a schema declaring the unit. false: nothing
    // changed - a stale or unbound handle, or a backing that is not mutable.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type clear() {
        assert(valid() && "OptionalProxy::clear on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (image->deallocate(pointerOffset).applied) {
            gate.recapture(image);
            return true;
        }
        if ((image->traitsCached() & traits::Mutable) == 0u) {
            return false;
        }
        auto* p = reinterpret_cast<Pointer<NonConstT>*>(image->get(pointerOffset));
        p->relOffset = 0;
        return true;
    }

private:
    // The Pointer slot the handle binds, through the handle's own access:
    // nullptr for an unbound or stale handle and for a mutable handle over
    // a backing that refuses mutable access, so every read reaches the
    // image through one gated path.
    const Pointer<NonConstT>* resolve() const {
        if (!valid()) {
            return nullptr;
        }
        return reinterpret_cast<const Pointer<NonConstT>*>(image->get(pointerOffset));
    }

    TImage image;
    AbsOffType pointerOffset;
    GenerationGate gate;
};

// True when Buffer<T>'s effective view is read-only: T is const, or a
// Buffer<U> / Proxy<U> whose innermost data is const (nested const bubbles
// up). Drives each handle's `TImage`: read-only views hold
// `const ResidentImage*`, mutable views `ResidentImage*` - whose non-const
// `get` returns nullptr on ReadOnlyImage, so writes fail fast.
template<typename T>
struct IsReadOnly {
    static constexpr bool value = std::is_const<T>::value;
};

template<typename U>
struct IsReadOnly<Buffer<U>> {
    static constexpr bool value = IsReadOnly<U>::value;
};

template<typename U, typename E>
struct IsReadOnly<Proxy<U, E>> {
    static constexpr bool value = std::is_const<U>::value;
};

template<typename U>
struct IsReadOnly<OptionalProxy<U>> {
    static constexpr bool value = std::is_const<U>::value;
};

// Proxy<T>: typed view onto one variable-size struct element inside an
// Array. Schemas partial-specialize per element type in `namespace n2io`,
// binding through EnableProxyFor so one specialization serves `T` and
// `const T`; the empty primary yields no accessors. A specialization is
// constructed from (image, offset, parent) - `parent` the gate of the
// Buffer handing the element out, null for an element named by offset
// alone - gates through GenerationGate{image, offset, parent} and hands
// its own gate to the handles of its fields.

template<typename T, typename TElement>
using EnableProxyFor = typename std::enable_if<std::is_same<typename std::remove_cv<T>::type, TElement>::value>::type;

// Propagate TSource's const-ness onto TTarget. Plain targets get outer
// const; the wrappers `Buffer<U>` / `Proxy<U>` / `OptionalProxy<U>` get
// INSIDE-const (`Buffer<const U>`, the IsReadOnly-recognised form - `const
// Buffer<U>` is NOT a read-only Buffer), recursively through nesting.
// `Array<T>` keeps outer-const semantics.

namespace impl {

template<typename TTarget, typename TSource>
struct ConstAs {
    using type = typename std::conditional<std::is_const<TSource>::value, const TTarget, TTarget>::type;
};

template<typename U, typename TSource>
struct ConstAs<Buffer<U>, TSource> {
    using type = Buffer<typename ConstAs<U, TSource>::type>;
};

template<typename U, typename TSource>
struct ConstAs<Proxy<U>, TSource> {
    using type = Proxy<typename ConstAs<U, TSource>::type>;
};

template<typename U, typename TSource>
struct ConstAs<OptionalProxy<U>, TSource> {
    using type = OptionalProxy<typename ConstAs<U, TSource>::type>;
};

// Paged ordinal->slot resolution with a per-handle cache of the
// LAST-resolved page, under a CacheGate as the data cache is. Repeat
// lookups within one page - the keyed consumer pattern - cost a bounds
// check and an entry fetch. A miss re-resolves the page table (kInvalidSlot
// when the map is not resident, the page is past the table, or the ordinal
// is at or past the page's stored prefix) and re-captures; table misses are
// NOT cached, since growth may map them without any change this handle
// would observe.
struct SlotMapPageCache {
    const LengthType* base = nullptr;
    LengthType length = 0;
    LengthType pageIndex = kInvalidSlot;  // nothing cached
    CacheGate key;

    LengthType slotOf(const ResidentImage* image, AbsOffType mapOffset, std::uint32_t ordinal) {
        const auto page = static_cast<LengthType>(ordinal >> kSlotMapPageBits);
        const auto entry = static_cast<LengthType>(ordinal & kSlotMapPageMask);
        if (page == pageIndex && key.valid()) {
            return entry < length ? base[entry] : kInvalidSlot;
        }
        const auto* outer = reinterpret_cast<const Array<Array<LengthType>>*>(image->get(mapOffset));
        if (outer == nullptr || page >= outer->length()) {
            return kInvalidSlot;
        }
        const auto& pageArray = outer->data()[page];
        const auto pageLength = pageArray.length();
        const LengthType* pageBase = pageLength > 0 ? pageArray.data() : nullptr;
        if (key.capture(image, mapOffset)) {
            base = pageBase;
            length = pageLength;
            pageIndex = page;
        }
        return entry < pageLength ? pageBase[entry] : kInvalidSlot;
    }
};

}  // namespace impl

template<typename TTarget, typename TSource>
using ConstAs = typename impl::ConstAs<TTarget, TSource>::type;

// (image, offset) where `offset` is the absolute offset of the `Array<T>`
// struct; reads reinterpret onto it directly, mutations dispatch to the
// schema-bound engine. Mutators are SFINAE-disabled on const T.

template<typename T>
class Buffer {
public:
    template<typename>
    friend class Buffer;

    using TValue = T;
    using TImage = typename std::conditional<IsReadOnly<T>::value, const ResidentImage*, ResidentImage*>::type;

    Buffer() :
        image{nullptr},
        offset{},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{} {
    }

    // `parent`, here and on every root form of a handle: the gate of the
    // unit or of the handle this one is acquired through.
    Buffer(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr) :
        image{image_},
        offset{offset_},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{image_, offset_, parent} {
        impl::markDirty(image, offset);
    }

    // Child form: `outer[i]` constructs its child pointing INTO the outer
    // payload, its data cache seeded from the outer's and the resident
    // inner `header`. Forced inline, measured: out of line MSVC stores
    // every member of the child per call.
    template<typename TOuterCached>
    N2IO_FORCE_INLINE Buffer(TImage image_,
                             AbsOffType offset_,
                             const GenerationGate& parent,
                             const char* header,
                             const impl::DataCache<TOuterCached>& outerDataCache) :
        image{image_},
        offset{offset_},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{image_, parent} {
        impl::markDirty(image, offset);
        dataCache.seed(header, outerDataCache);
    }

    // Slot-map-bound form for columns parallel to a table's key: enables
    // `has(PersistentId)` and `operator[](PersistentId)`.
    Buffer(TImage image_,
           AbsOffType offset_,
           AbsOffType slotMapOffset_,
           ObjectType boundObjectType,
           const GenerationGate* parent = nullptr) :
        image{image_},
        offset{offset_},
        slotMapOffset{slotMapOffset_},
        space{impl::captureSpace(image_, boundObjectType)},
        gate{image_, offset_, parent} {
        impl::markDirty(image, offset);
    }

    template<typename U, typename std::enable_if<IsCompatible<T, U>::value, int>::type = 0>
    Buffer(Buffer<U>& src) :
        image{src.image},
        offset{src.offset},
        slotMapOffset{src.slotMapOffset},
        space{src.space},
        gate{src.gate} {
    }

    template<typename U, typename std::enable_if<IsCompatible<T, U>::value, int>::type = 0>
    Buffer(const Buffer<U>& src) :
        image{src.image},
        offset{src.offset},
        slotMapOffset{src.slotMapOffset},
        space{src.space},
        gate{src.gate} {
    }

    template<typename U, typename std::enable_if<IsCompatible<T, U>::value, int>::type = 0>
    Buffer(Buffer<U>&& src) :
        image{src.image},
        offset{src.offset},
        slotMapOffset{src.slotMapOffset},
        space{src.space},
        gate{src.gate} {
    }

    explicit operator bool() const {
        return image != nullptr && valid();
    }

    bool valid() const {
        return gate.valid(image, offset, sizeof(Array<T>), slotMapOffset);
    }

    LengthType length() const {
        if (dataCache.valid()) {
            return dataCache.resolved.length;
        }
        return resolve().length;
    }

    // SHORT-LIVED raw pointer: ANY structural mutation invalidates it, and
    // no generation check can protect a pointer the caller still holds.
    T* data() {
        if (dataCache.valid()) {
            return dataCache.resolved.base;
        }
        return resolve().base;
    }

    const T* data() const {
        if (dataCache.valid()) {
            return dataCache.resolved.base;
        }
        return resolve().base;
    }

    // Preconditioned (resident Array, `i < length()`): debug-asserts on
    // miss, release is `std::vector::operator[]` semantics. Same for the
    // PersistentId-keyed form.
    T& operator[](LengthType i) {
        assert(valid() && "Buffer operator[] on stale handle - the image was structurally mutated since "
                          "this Buffer was acquired. Re-call getJointIds(lod) (or the equivalent) "
                          "after resize / allocate / evict / etc.");
        T* d = data();
        assert(d != nullptr && "Buffer operator[] on Image with no resident Array");
        N2IO_ASSUME_TRUE(d != nullptr);
        assert(i < length() && "Buffer operator[] index out of range");
        return d[i];
    }

    const T& operator[](LengthType i) const {
        assert(valid() && "Buffer operator[] on stale handle - re-acquire after structural mutation");
        const T* d = data();
        assert(d != nullptr && "Buffer operator[] on Image with no resident Array");
        N2IO_ASSUME_TRUE(d != nullptr);
        assert(i < length() && "Buffer operator[] index out of range");
        return d[i];
    }

    // False on unbound buffers. The space gate is part of the check: a PID
    // assigned in fragment A refuses to resolve in fragment B's bound buffer
    // even at an identical ordinal.
    bool has(PersistentId k) const {
        if (image == nullptr) {
            return false;
        }
        if (!valid()) {
            return false;
        }
        if (slotMapOffset == kNoSlotMapOffset) {
            return false;
        }
        if (k.space() != space) {
            return false;
        }
        return pageCache.slotOf(image, slotMapOffset, k.ordinal()) != kInvalidSlot;
    }

    // Preconditioned on `has(k)`.
    T& operator[](PersistentId k) {
        assert(image != nullptr && "Buffer key-index on null Image");
        assert(valid() && "Buffer key-index on stale handle - re-acquire after structural mutation");
        assert(slotMapOffset != kNoSlotMapOffset && "Buffer key-index requires slot-map binding");
        assert(k.space() == space &&
               "Buffer key-index PID belongs to a different fragment or table (ObjectType) - cross-fragment lookup must "
               "use the owning fragment's view");
        const auto slot = pageCache.slotOf(image, slotMapOffset, k.ordinal());
        assert(slot != kInvalidSlot && "Buffer key-index does not resolve (unmapped ordinal or tombstoned slot)");
        return (*this)[static_cast<LengthType>(slot)];
    }

    const T& operator[](PersistentId k) const {
        return const_cast<Buffer<T>*>(this)->operator[](k);
    }

    T* begin() {
        return data();
    }

    T* end() {
        return data() + length();
    }

    const T* cbegin() const {
        return data();
    }

    const T* cend() const {
        return data() + length();
    }

    const T* begin() const {
        return cbegin();
    }

    const T* end() const {
        return cend();
    }

    // Every mutation verb returns `true` when the requested edit is in
    // effect (including a no-op that already holds) and `false` when
    // refused - stale handle, unknown unit, out-of-range span, a slot-map
    // assign preflight refusal, a diverged table under Propagation::On -
    // with nothing mutated. Under Propagation::On a declared parallel column
    // edits the whole ENTRY; Off edits this array alone.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type resize(LengthType newLength,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer::resize on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        // Same-length fast path under Off ONLY: there the caller owns group
        // consistency, so "already newLength long" is the whole verdict and
        // one get() beats the engine's dirty() lookup + schema walk - this
        // dominates edit-in-place workloads over an already-sized image.
        // Under On the same-length resize must still route through the
        // engine so the applied no-op is gated on the whole group's
        // consistency (a diverged group refuses; repair via Off).
        if (propagation == Propagation::Off) {
            auto* current = reinterpret_cast<const Array<T>*>(image->get(offset));
            if (current != nullptr && current->length() == newLength) {
                return true;
            }
        }
        const LengthType one = newLength;
        const OperationResult result = image->resize(offset, &one, LengthType{1u}, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // `insert` opens `numElements` zero-initialised slots at `index` (survivors
    // shift up); `remove` deletes [index, index + numElements) (survivors shift
    // down). `insert(length(), n)` == `resize(length() + n)`;
    // `remove(length() - n, n)` == `resize(length() - n)`. `numElements == 0` is
    // a successful no-op resolved HERE: the Image tier refuses a zero count.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type insert(LengthType index,
                                                                         LengthType numElements = 1u,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer::insert on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->insert(offset, index, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type remove(LengthType index,
                                                                         LengthType numElements = 1u,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer::remove on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->remove(offset, index, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // Identity-preserving reorder: [fromIndex, fromIndex + numElements) lands at
    // `toIndex` in the RESULT, displaced elements shift by `numElements` the other
    // way; on a slot-map ids column the PersistentIds travel with their
    // entries. `fromIndex == toIndex` and `numElements == 0` are successful
    // no-ops.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type move(LengthType fromIndex,
                                                                       LengthType toIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer::move on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->move(offset, fromIndex, offset, toIndex, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // Cross-unit form: the span lands at `toIndex` in `target`, the SAME
    // declared column (any row of it) of ANOTHER unit of this unit's (type,
    // version) family (a target bound to THIS array degrades to the reorder
    // above). The PersistentIds
    // travel as-is - ordinals are fragment-scoped; the destination's
    // ordinalToSlot adopts them, the source's tombstones. Both handles must
    // bind one image (cross-fragment moves are remap territory); mismatched
    // (type, version) or member also refuse. An applied cross-unit edit
    // affects the source unit from the leaving index on and the target unit
    // from the landing index on, and shifts the start of whichever unit
    // follows the other: each handle is validated by its own bytes, so a
    // header before both ranges survives unless its unit's start shifted
    // and a proxy at or past a moved index refuses. Deliberately NO refresh of
    // the captured generations here or in the other cross-unit overloads: a
    // refresh would forge validity over bytes the edit moved. A target
    // bound to THIS array is the reorder, and both handles re-capture as
    // the reorder does. A null `target` is refused like a stale one.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type move(LengthType fromIndex,
                                                                       Buffer* target,
                                                                       LengthType toIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        if (target == nullptr) {
            return false;
        }
        assert(valid() && "Buffer::move on stale handle - re-acquire after structural mutation");
        assert(target->valid() && "Buffer::move target on stale handle - re-acquire after structural mutation");
        if (!valid() || !target->valid()) {
            return false;
        }
        if (image != target->image) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->move(offset, fromIndex, target->offset, toIndex, numElements, propagation);
        if (target->offset == offset) {
            offset = result.targetOffset;
            target->offset = offset;
            gate.recapture(image, &target->gate);
        }
        dataCache.reset();
        target->dataCache.reset();
        return result.applied;
    }

    // Duplicate [srcIndex, srcIndex + numElements) at dstIndex, sources intact.
    // Identities never duplicate: under Propagation::On the whole entries
    // copy with FRESH PersistentIds assigned on the ids column. Refusal set
    // of insert, plus ordinal exhaustion.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type copy(LengthType srcIndex,
                                                                       LengthType dstIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer::copy on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->copy(offset, srcIndex, offset, dstIndex, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // Cross-unit form: identity rule of the in-array copy, refusal set of
    // the cross-unit move.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type copy(LengthType srcIndex,
                                                                       Buffer* target,
                                                                       LengthType dstIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        if (target == nullptr) {
            return false;
        }
        assert(valid() && "Buffer::copy on stale handle - re-acquire after structural mutation");
        assert(target->valid() && "Buffer::copy target on stale handle - re-acquire after structural mutation");
        if (!valid() || !target->valid()) {
            return false;
        }
        if (image != target->image) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->copy(offset, srcIndex, target->offset, dstIndex, numElements, propagation);
        if (target->offset == offset) {
            offset = result.targetOffset;
            target->offset = offset;
            gate.recapture(image, &target->gate);
        }
        dataCache.reset();
        target->dataCache.reset();
        return result.applied;
    }

private:
    // The miss of length() / data(): the resident Array's span, captured;
    // empty for a stale handle or an image with no resident Array. Out of
    // line, measured: with the capture inside them MSVC stops inlining the
    // accessors at the read sites, with it here they are the dataCache.valid() test.
    N2IO_NO_INLINE impl::CachedSpan<T> resolve() const {
        if (!valid()) {
            return {nullptr, LengthType{0}};
        }
        auto* array = reinterpret_cast<const Array<T>*>(image->get(offset));
        if (array == nullptr) {
            return {nullptr, LengthType{0}};
        }
        const impl::CachedSpan<T> span{const_cast<T*>(array->data()), array->length()};
        dataCache.capture(image, offset, span);
        return span;
    }

    TImage image;
    AbsOffType offset;
    AbsOffType slotMapOffset;
    mutable impl::SlotMapPageCache pageCache;
    IdSpace space;
    GenerationGate gate;
    mutable impl::DataCache<impl::CachedSpan<T>> dataCache;
};

// `Array<n2io::String>` = `Array<Array<char>>` = `Buffer<Buffer<char>>`.

template<typename T>
class Buffer<Buffer<T>> {
public:
    template<typename>
    friend class Buffer;

    using TValue = T;
    using TImage = typename std::conditional<IsReadOnly<Buffer<T>>::value, const ResidentImage*, ResidentImage*>::type;

private:
    using TDataCache = impl::DataCache<impl::CachedHeader<Array<Array<T>>>>;

    // The child over inner Array `i` of a resolved outer. Forced inline: out
    // of line every member of the child is stored, inline the caller keeps
    // the ones it reads.
    template<class TChild>
    N2IO_FORCE_INLINE static TChild child(TImage outerImage,
                                          AbsOffType outerOffset,
                                          const GenerationGate& outerGate,
                                          const Array<Array<T>>* outer,
                                          LengthType i,
                                          const TDataCache& outerDataCache) {
        return TChild{outerImage,
                      impl::elementOffset(outerOffset, *outer, i),
                      outerGate,
                      reinterpret_cast<const char*>(&outer->data()[i]),
                      outerDataCache};
    }

    // `TChild` is the handle a dereference yields: the mutable child from a
    // mutable handle, the read-only child from a const one - the same
    // const propagation as operator[].
    template<class TChild>
    class IteratorOf {
    public:
        IteratorOf() :
            image{nullptr},
            outerOffset{},
            index{} {
        }

        IteratorOf(TImage image_,
                   AbsOffType outerOffset_,
                   LengthType index_,
                   const GenerationGate& outerGate_,
                   const TDataCache& outerDataCache_) :
            image{image_},
            outerOffset{outerOffset_},
            index{index_},
            outerGate{outerGate_},
            outerDataCache{outerDataCache_} {
        }

        // The iterator binds the outer header alone: it reads no slot map.
        TChild operator*() const {
            assert(outerGate.valid(image, outerOffset, sizeof(Array<Array<T>>)) &&
                   "Buffer<Buffer> iterator dereferenced on stale handle - re-acquire after structural mutation");
            const auto* outer = outerDataCache.valid() ? outerDataCache.resolved.array
                                                       : reinterpret_cast<const Array<Array<T>>*>(image->get(outerOffset));
            return child<TChild>(image, outerOffset, outerGate, outer, index, outerDataCache);
        }

        IteratorOf& operator++() {
            ++index;
            return *this;
        }

        bool operator==(const IteratorOf& rhs) const {
            return image == rhs.image && outerOffset == rhs.outerOffset && index == rhs.index;
        }

        bool operator!=(const IteratorOf& rhs) const {
            return !(*this == rhs);
        }

    private:
        TImage image;
        AbsOffType outerOffset;
        LengthType index;
        GenerationGate outerGate;
        // The outer's cache as begin() / end() left it.
        TDataCache outerDataCache;
    };

    using Iterator = IteratorOf<Buffer<T>>;
    using ConstIterator = IteratorOf<Buffer<ConstAs<T, const int>>>;

public:
    Buffer() :
        image{nullptr},
        offset{},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{} {
    }

    Buffer(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr) :
        image{image_},
        offset{offset_},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{image_, offset_, parent} {
        impl::markDirty(image, offset);
    }

    template<typename TOuterCached>
    N2IO_FORCE_INLINE Buffer(TImage image_,
                             AbsOffType offset_,
                             const GenerationGate& parent,
                             const char* header,
                             const impl::DataCache<TOuterCached>& outerDataCache) :
        image{image_},
        offset{offset_},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{image_, parent} {
        impl::markDirty(image, offset);
        dataCache.seed(header, outerDataCache);
    }

    Buffer(TImage image_,
           AbsOffType offset_,
           AbsOffType slotMapOffset_,
           ObjectType boundObjectType,
           const GenerationGate* parent = nullptr) :
        image{image_},
        offset{offset_},
        slotMapOffset{slotMapOffset_},
        space{impl::captureSpace(image_, boundObjectType)},
        gate{image_, offset_, parent} {
        impl::markDirty(image, offset);
    }

    template<typename U, typename std::enable_if<IsCompatible<T, U>::value, int>::type = 0>
    Buffer(Buffer<Buffer<U>>& src) :
        image{src.image},
        offset{src.offset},
        slotMapOffset{src.slotMapOffset},
        space{src.space},
        gate{src.gate} {
    }

private:
    // kInvalidSlot when the key cannot resolve; the branches survive NDEBUG
    // (same -Wnull-dereference reason as the index form).
    LengthType keyedSlot(PersistentId k) const {
        assert(image != nullptr && "Buffer<Buffer> key-index on null Image");
        assert(valid() && "Buffer<Buffer> key-index on stale handle - re-acquire after structural mutation");
        assert(slotMapOffset != kNoSlotMapOffset && "Buffer<Buffer> key-index requires slot-map binding");
        assert(k.space() == space &&
               "Buffer<Buffer> key-index PID belongs to a different fragment or table (ObjectType) - cross-fragment lookup "
               "must use the owning fragment's view");
        if (image == nullptr || slotMapOffset == kNoSlotMapOffset) {
            return kInvalidSlot;
        }
        const auto slot = pageCache.slotOf(image, slotMapOffset, k.ordinal());
        assert(slot != kInvalidSlot && "Buffer<Buffer> key-index does not resolve (unmapped ordinal or tombstoned slot)");
        return slot;
    }

public:
    template<typename U, typename std::enable_if<IsCompatible<T, U>::value, int>::type = 0>
    Buffer(const Buffer<Buffer<U>>& src) :
        image{src.image},
        offset{src.offset},
        slotMapOffset{src.slotMapOffset},
        space{src.space},
        gate{src.gate} {
    }

    explicit operator bool() const {
        return image != nullptr && valid();
    }

    bool valid() const {
        return gate.valid(image, offset, sizeof(Array<Array<T>>), slotMapOffset);
    }

    LengthType length() const {
        auto* outer = resolve();
        return outer != nullptr ? outer->length() : LengthType{0};
    }

    Buffer<T> operator[](LengthType i) {
        assert(valid() && "Buffer<Buffer> operator[] on stale handle - re-acquire after structural mutation");
        auto* outer = resolve();
        assert(outer != nullptr && "Buffer<Buffer> operator[] on Image with no resident Array");
        // Degrade to an invalid child rather than dereference null. The
        // branch has to exist: `__builtin_unreachable` does not suppress
        // -Wnull-dereference, which gcc raises before the unreachable path
        // is pruned.
        if (outer == nullptr) {
            return Buffer<T>{};
        }
        assert(i < outer->length() && "Buffer<Buffer> operator[] index out of range");
        return child<Buffer<T>>(image, offset, gate, outer, i, dataCache);
    }

    // `ConstAs<T, const int>` propagates const INTO the wrapper so the child
    // lands on the read-only partial specialization; outer-const
    // (`const Proxy<U>`) would fall through to the primary Buffer<T>.
    Buffer<ConstAs<T, const int>> operator[](LengthType i) const {
        assert(valid() && "Buffer<Buffer> operator[] on stale handle - re-acquire after structural mutation");
        auto* outer = resolve();
        assert(outer != nullptr && "Buffer<Buffer> operator[] on Image with no resident Array");
        if (outer == nullptr) {
            return Buffer<ConstAs<T, const int>>{};
        }
        assert(i < outer->length() && "Buffer<Buffer> operator[] index out of range");
        return child<Buffer<ConstAs<T, const int>>>(image, offset, gate, outer, i, dataCache);
    }

    bool has(PersistentId k) const {
        if (image == nullptr) {
            return false;
        }
        if (!valid()) {
            return false;
        }
        if (slotMapOffset == kNoSlotMapOffset) {
            return false;
        }
        if (k.space() != space) {
            return false;
        }
        return pageCache.slotOf(image, slotMapOffset, k.ordinal()) != kInvalidSlot;
    }

    // Preconditioned on `has(k)`. Each form resolves the slot and takes its
    // own positional subscript: the const form never constructs a mutable
    // child (a Proxy / OptionalProxy child has no mutable-to-const
    // conversion).
    Buffer<T> operator[](PersistentId k) {
        const auto slot = keyedSlot(k);
        if (slot == kInvalidSlot) {
            return Buffer<T>{};
        }
        return (*this)[static_cast<LengthType>(slot)];
    }

    Buffer<ConstAs<T, const int>> operator[](PersistentId k) const {
        const auto slot = keyedSlot(k);
        if (slot == kInvalidSlot) {
            return Buffer<ConstAs<T, const int>>{};
        }
        return (*this)[static_cast<LengthType>(slot)];
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type resize(LengthType newLength,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<Buffer>::resize on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        auto* outer = resolve();
        if (propagation == Propagation::Off && outer != nullptr && outer->length() == newLength) {
            return true;
        }
        const LengthType one = newLength;
        const OperationResult result = image->resize(offset, &one, LengthType{1u}, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // Whole-column shape in one structural transaction: `lengths` is the
    // DFS-preorder stream over the new shape - {outerLength, entry0Len,
    // entry0's own Array members..., entry1Len, ...}; for scalar entries
    // exactly 1 + outerLength values, for record entries their Array members
    // follow each entry length. A stream that does not announce every entry
    // refuses here; the engine then measures the stream against the entry
    // type before any mutation and refuses one that runs short or long.
    // Kept prefixes preserved, new bytes zeroed. Streams never cascade
    // (their reach ends at SlotMaps), hence Propagation::Off.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type resize(const LengthType* lengths, LengthType numLengths) {
        assert(valid() && "Buffer<Buffer>::resize on stale handle - re-acquire after structural mutation");
        if (!valid() || lengths == nullptr || numLengths == 0u || lengths[0] >= numLengths) {
            return false;
        }
        const OperationResult result = image->resize(offset, lengths, numLengths, Propagation::Off);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // `insert` opens `numElements` EMPTY inner arrays; shifted entries carry their
    // whole payloads. `remove` reclaims the removed entries' payloads.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type insert(LengthType index,
                                                                         LengthType numElements = 1u,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<Buffer>::insert on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->insert(offset, index, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type remove(LengthType index,
                                                                         LengthType numElements = 1u,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<Buffer>::remove on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->remove(offset, index, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // Entries carry their whole payloads to their new slots.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type move(LengthType fromIndex,
                                                                       LengthType toIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<Buffer>::move on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->move(offset, fromIndex, offset, toIndex, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type move(LengthType fromIndex,
                                                                       Buffer* target,
                                                                       LengthType toIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        if (target == nullptr) {
            return false;
        }
        assert(valid() && "Buffer<Buffer>::move on stale handle - re-acquire after structural mutation");
        assert(target->valid() && "Buffer<Buffer>::move target on stale handle - re-acquire after structural mutation");
        if (!valid() || !target->valid()) {
            return false;
        }
        if (image != target->image) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->move(offset, fromIndex, target->offset, toIndex, numElements, propagation);
        if (target->offset == offset) {
            offset = result.targetOffset;
            target->offset = offset;
            gate.recapture(image, &target->gate);
        }
        dataCache.reset();
        target->dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type copy(LengthType srcIndex,
                                                                       LengthType dstIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<Buffer>::copy on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->copy(offset, srcIndex, offset, dstIndex, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type copy(LengthType srcIndex,
                                                                       Buffer* target,
                                                                       LengthType dstIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        if (target == nullptr) {
            return false;
        }
        assert(valid() && "Buffer<Buffer>::copy on stale handle - re-acquire after structural mutation");
        assert(target->valid() && "Buffer<Buffer>::copy target on stale handle - re-acquire after structural mutation");
        if (!valid() || !target->valid()) {
            return false;
        }
        if (image != target->image) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->copy(offset, srcIndex, target->offset, dstIndex, numElements, propagation);
        if (target->offset == offset) {
            offset = result.targetOffset;
            target->offset = offset;
            gate.recapture(image, &target->gate);
        }
        dataCache.reset();
        target->dataCache.reset();
        return result.applied;
    }

    // begin and end hold the same handle and differ in the index alone, so
    // an empty or unbound range begins at its end and a live handle over a
    // zero-length outer array never starts.
    Iterator begin() {
        resolve();
        return Iterator{image, offset, 0u, gate, dataCache};
    }

    Iterator end() {
        resolve();
        return Iterator{image, offset, length(), gate, dataCache};
    }

    ConstIterator cbegin() const {
        resolve();
        return ConstIterator{image, offset, 0u, gate, dataCache};
    }

    ConstIterator cend() const {
        resolve();
        return ConstIterator{image, offset, length(), gate, dataCache};
    }

    ConstIterator begin() const {
        return cbegin();
    }

    ConstIterator end() const {
        return cend();
    }

private:
    const Array<Array<T>>* resolve() const {
        if (dataCache.valid()) {
            return dataCache.resolved.array;
        }
        if (!valid()) {
            return nullptr;
        }
        auto* outer = reinterpret_cast<const Array<Array<T>>*>(image->get(offset));
        if (outer == nullptr) {
            return nullptr;
        }
        dataCache.capture(image, offset, {outer});
        return outer;
    }

    TImage image;
    AbsOffType offset;
    AbsOffType slotMapOffset;
    mutable impl::SlotMapPageCache pageCache;
    IdSpace space;
    GenerationGate gate;
    mutable TDataCache dataCache;
};

// `operator[]` yields a `Proxy<T>` bound to one element. T is named only
// through the dependent `Array<T>` reinterpret, so the schema header emits
// extern-template + explicit instantiations in its impl TU where T is
// complete (Array<T>'s is_trivially_copyable static_assert needs it). The
// bodies naming Array<T> stay out-of-line: MSVC's `extern template class`
// does NOT suppress in-class inline bodies, so inlining would force every
// client TU to instantiate Array<T> with an incomplete T.
// A schema exporting such an instantiation under declspec is told the
// GenerationGate member needs a dll-interface; header-only, it needs none.

N2IO_IGNORE_DLL_INTERFACE_PUSH
template<typename T>
class Buffer<Proxy<T>> {
public:
    template<typename>
    friend class Buffer;

    using TValue = Proxy<T>;
    using TImage = typename std::conditional<IsReadOnly<Proxy<T>>::value, const ResidentImage*, ResidentImage*>::type;

    N2IOAPI_TEMPLATE_MEMBER Buffer() :
        image{nullptr},
        offset{},
        gate{} {
    }

    N2IOAPI_TEMPLATE_MEMBER Buffer(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr) :
        image{image_},
        offset{offset_},
        gate{image_, offset_, parent} {
        impl::markDirty(image, offset);
    }

    template<typename TOuterCached>
    N2IO_FORCE_INLINE Buffer(TImage image_,
                             AbsOffType offset_,
                             const GenerationGate& parent,
                             const char* header,
                             const impl::DataCache<TOuterCached>& outerDataCache) :
        image{image_},
        offset{offset_},
        gate{image_, parent} {
        impl::markDirty(image, offset);
        dataCache.seed(header, outerDataCache);
    }

    N2IOAPI_TEMPLATE_MEMBER explicit operator bool() const {
        return image != nullptr && valid();
    }

    N2IOAPI_TEMPLATE_MEMBER bool valid() const;
    N2IOAPI_TEMPLATE_MEMBER LengthType length() const;
    N2IOAPI_TEMPLATE_MEMBER Proxy<T> operator[](LengthType i);
    N2IOAPI_TEMPLATE_MEMBER Proxy<const T> operator[](LengthType i) const;

    // Length-stream form over struct entries: {outerLength, then per entry ONE
    // length per Array member in declared order}. Out-of-line, instantiated
    // where T is complete. Not a template, so no SFINAE gate: asserts and
    // refuses (`false`) on read-only entry views.
    N2IOAPI_TEMPLATE_MEMBER bool resize(const LengthType* lengths, LengthType numLengths);

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type resize(LengthType newLength,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<Proxy>::resize on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (propagation == Propagation::Off && length() == newLength) {
            return true;
        }
        const LengthType one = newLength;
        const OperationResult result = image->resize(offset, &one, LengthType{1u}, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // `insert` opens `numElements` default-shaped entries (empty inner arrays);
    // shifted entries carry their whole payloads. `remove` reclaims the
    // removed entries' payloads.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type insert(LengthType index,
                                                                         LengthType numElements = 1u,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<Proxy>::insert on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->insert(offset, index, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type remove(LengthType index,
                                                                         LengthType numElements = 1u,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<Proxy>::remove on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->remove(offset, index, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // Entries carry their whole payloads to their new slots.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type move(LengthType fromIndex,
                                                                       LengthType toIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<Proxy>::move on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->move(offset, fromIndex, offset, toIndex, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type move(LengthType fromIndex,
                                                                       Buffer* target,
                                                                       LengthType toIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        if (target == nullptr) {
            return false;
        }
        assert(valid() && "Buffer<Proxy>::move on stale handle - re-acquire after structural mutation");
        assert(target->valid() && "Buffer<Proxy>::move target on stale handle - re-acquire after structural mutation");
        if (!valid() || !target->valid()) {
            return false;
        }
        if (image != target->image) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->move(offset, fromIndex, target->offset, toIndex, numElements, propagation);
        if (target->offset == offset) {
            offset = result.targetOffset;
            target->offset = offset;
            gate.recapture(image, &target->gate);
        }
        dataCache.reset();
        target->dataCache.reset();
        return result.applied;
    }

    // Copies carry the whole payloads.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type copy(LengthType srcIndex,
                                                                       LengthType dstIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<Proxy>::copy on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->copy(offset, srcIndex, offset, dstIndex, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type copy(LengthType srcIndex,
                                                                       Buffer* target,
                                                                       LengthType dstIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        if (target == nullptr) {
            return false;
        }
        assert(valid() && "Buffer<Proxy>::copy on stale handle - re-acquire after structural mutation");
        assert(target->valid() && "Buffer<Proxy>::copy target on stale handle - re-acquire after structural mutation");
        if (!valid() || !target->valid()) {
            return false;
        }
        if (image != target->image) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->copy(offset, srcIndex, target->offset, dstIndex, numElements, propagation);
        if (target->offset == offset) {
            offset = result.targetOffset;
            target->offset = offset;
            gate.recapture(image, &target->gate);
        }
        dataCache.reset();
        target->dataCache.reset();
        return result.applied;
    }

private:
    N2IOAPI_TEMPLATE_MEMBER const Array<T>* resolve() const;

    TImage image;
    AbsOffType offset;
    GenerationGate gate;
    mutable impl::DataCache<impl::CachedHeader<Array<T>>> dataCache;
};
N2IO_IGNORE_DLL_INTERFACE_POP

N2IO_IGNORE_SUGGEST_NORETURN_PUSH
template<typename T>
bool Buffer<Proxy<T>>::resize(const LengthType* lengths, LengthType numLengths) {
    if (std::is_const<T>::value) {
        assert(false && "Buffer<Proxy<const T>>::resize(lengths, count) on a read-only entry view");
        return false;
    }
    assert(valid() && "Buffer<Proxy>::resize on stale handle - re-acquire after structural mutation");
    if (!valid() || lengths == nullptr || numLengths == 0u) {
        return false;
    }
    // Compiles for the const instantiation too; unreachable there.
    auto* mutImage = const_cast<ResidentImage*>(static_cast<const ResidentImage*>(image));
    const OperationResult result = mutImage->resize(offset, lengths, numLengths, Propagation::Off);
    assert(result.applied && "Buffer<Proxy>::resize: stream does not match the entry type's Array members");
    offset = result.targetOffset;
    gate.recapture(mutImage);
    dataCache.reset();
    return result.applied;
}
N2IO_IGNORE_SUGGEST_NORETURN_POP

template<typename T>
bool Buffer<Proxy<T>>::valid() const {
    return gate.valid(image, offset, sizeof(Array<T>));
}

template<typename T>
const Array<T>* Buffer<Proxy<T>>::resolve() const {
    if (dataCache.valid()) {
        return dataCache.resolved.array;
    }
    if (!valid()) {
        return nullptr;
    }
    auto* array = reinterpret_cast<const Array<T>*>(image->get(offset));
    if (array == nullptr) {
        return nullptr;
    }
    dataCache.capture(image, offset, {array});
    return array;
}

template<typename T>
LengthType Buffer<Proxy<T>>::length() const {
    auto* array = resolve();
    return array != nullptr ? array->length() : LengthType{0};
}

// Unlike `Buffer<Buffer<T>>` and `Buffer<OptionalProxy<T>>`, a null array
// cannot degrade to an empty element: a Proxy has no empty state.
template<typename T>
Proxy<T> Buffer<Proxy<T>>::operator[](LengthType i) {
    assert(valid() && "Buffer<Proxy> operator[] on stale handle - re-acquire after structural mutation");
    auto* array = resolve();
    assert(array != nullptr && "Buffer<Proxy> operator[] on Image with no resident Array");
    N2IO_ASSUME_TRUE(array != nullptr);
    assert(i < array->length() && "Buffer<Proxy> operator[] index out of range");
    return Proxy<T>(image, impl::elementOffset(offset, *array, i), &gate);
}

template<typename T>
Proxy<const T> Buffer<Proxy<T>>::operator[](LengthType i) const {
    assert(valid() && "Buffer<Proxy> operator[] on stale handle - re-acquire after structural mutation");
    auto* array = resolve();
    assert(array != nullptr && "Buffer<Proxy> operator[] on Image with no resident Array");
    N2IO_ASSUME_TRUE(array != nullptr);
    assert(i < array->length() && "Buffer<Proxy> operator[] index out of range");
    return Proxy<const T>(image, impl::elementOffset(offset, *array, i), &gate);
}

// `operator[](i)` binds to the i-th Pointer SLOT's offset (not the
// target's), so the proxy survives outer-array resizes. Fresh slots are
// zero-init, i.e. null.
template<typename T>
class Buffer<OptionalProxy<T>> {
public:
    template<typename>
    friend class Buffer;

    using TValue = OptionalProxy<T>;
    using TImage = typename std::conditional<IsReadOnly<OptionalProxy<T>>::value, const ResidentImage*, ResidentImage*>::type;

    Buffer() :
        image{nullptr},
        offset{},
        gate{} {
    }

    Buffer(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr) :
        image{image_},
        offset{offset_},
        gate{image_, offset_, parent} {
        impl::markDirty(image, offset);
    }

    template<typename TOuterCached>
    N2IO_FORCE_INLINE Buffer(TImage image_,
                             AbsOffType offset_,
                             const GenerationGate& parent,
                             const char* header,
                             const impl::DataCache<TOuterCached>& outerDataCache) :
        image{image_},
        offset{offset_},
        gate{image_, parent} {
        impl::markDirty(image, offset);
        dataCache.seed(header, outerDataCache);
    }

    explicit operator bool() const {
        return image != nullptr && valid();
    }

    bool valid() const;

    LengthType length() const;
    OptionalProxy<T> operator[](LengthType i);
    OptionalProxy<const T> operator[](LengthType i) const;

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type resize(LengthType newLength,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<OptionalProxy>::resize on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (propagation == Propagation::Off && length() == newLength) {
            return true;
        }
        const LengthType one = newLength;
        const OperationResult result = image->resize(offset, &one, LengthType{1u}, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // `insert` opens `numElements` NULL slots (allocate() them to populate);
    // shifted slots carry their targets. `remove` reclaims the removed
    // slots' target subtrees.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type insert(LengthType index,
                                                                         LengthType numElements = 1u,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<OptionalProxy>::insert on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->insert(offset, index, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type remove(LengthType index,
                                                                         LengthType numElements = 1u,
                                                                         Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<OptionalProxy>::remove on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->remove(offset, index, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    // Slots carry their targets to their new positions.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type move(LengthType fromIndex,
                                                                       LengthType toIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<OptionalProxy>::move on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->move(offset, fromIndex, offset, toIndex, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type move(LengthType fromIndex,
                                                                       Buffer* target,
                                                                       LengthType toIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        if (target == nullptr) {
            return false;
        }
        assert(valid() && "Buffer<OptionalProxy>::move on stale handle - re-acquire after structural mutation");
        assert(target->valid() && "Buffer<OptionalProxy>::move target on stale handle - re-acquire after structural mutation");
        if (!valid() || !target->valid()) {
            return false;
        }
        if (image != target->image) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->move(offset, fromIndex, target->offset, toIndex, numElements, propagation);
        if (target->offset == offset) {
            offset = result.targetOffset;
            target->offset = offset;
            gate.recapture(image, &target->gate);
        }
        dataCache.reset();
        target->dataCache.reset();
        return result.applied;
    }

    // Populated slots' target subtrees are duplicated, null slots stay null.
    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type copy(LengthType srcIndex,
                                                                       LengthType dstIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<OptionalProxy>::copy on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->copy(offset, srcIndex, offset, dstIndex, numElements, propagation);
        offset = result.targetOffset;
        gate.recapture(image);
        dataCache.reset();
        return result.applied;
    }

    template<typename..., typename U = T>
    typename std::enable_if<!std::is_const<U>::value, bool>::type copy(LengthType srcIndex,
                                                                       Buffer* target,
                                                                       LengthType dstIndex,
                                                                       LengthType numElements,
                                                                       Propagation propagation = Propagation::On) {
        if (target == nullptr) {
            return false;
        }
        assert(valid() && "Buffer<OptionalProxy>::copy on stale handle - re-acquire after structural mutation");
        assert(target->valid() && "Buffer<OptionalProxy>::copy target on stale handle - re-acquire after structural mutation");
        if (!valid() || !target->valid()) {
            return false;
        }
        if (image != target->image) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->copy(offset, srcIndex, target->offset, dstIndex, numElements, propagation);
        if (target->offset == offset) {
            offset = result.targetOffset;
            target->offset = offset;
            gate.recapture(image, &target->gate);
        }
        dataCache.reset();
        target->dataCache.reset();
        return result.applied;
    }

private:
    // The wire column is Array<Pointer<T>> over the NON-const target: a
    // const handle (`OptionalProxy<const T>`) views the same bytes.
    using TWire = Array<Pointer<typename std::remove_const<T>::type>>;

    // Out-of-line to keep Pointer<T> uninstantiated in client TUs.
    const TWire* resolve() const;

    TImage image;
    AbsOffType offset;
    GenerationGate gate;
    mutable impl::DataCache<impl::CachedHeader<TWire>> dataCache;
};

template<typename T>
bool Buffer<OptionalProxy<T>>::valid() const {
    return gate.valid(image, offset, sizeof(TWire));
}

template<typename T>
const typename Buffer<OptionalProxy<T>>::TWire* Buffer<OptionalProxy<T>>::resolve() const {
    if (dataCache.valid()) {
        return dataCache.resolved.array;
    }
    if (!valid()) {
        return nullptr;
    }
    auto* array = reinterpret_cast<const TWire*>(image->get(offset));
    if (array == nullptr) {
        return nullptr;
    }
    dataCache.capture(image, offset, {array});
    return array;
}

template<typename T>
LengthType Buffer<OptionalProxy<T>>::length() const {
    auto* array = resolve();
    return array != nullptr ? array->length() : LengthType{0};
}

template<typename T>
OptionalProxy<T> Buffer<OptionalProxy<T>>::operator[](LengthType i) {
    assert(valid() && "Buffer<OptionalProxy> operator[] on stale handle - re-acquire after structural mutation");
    auto* array = resolve();
    assert(array != nullptr && "Buffer<OptionalProxy> operator[] on Image with no resident Array");
    if (array == nullptr) {
        return OptionalProxy<T>{};
    }
    assert(i < array->length() && "Buffer<OptionalProxy> operator[] index out of range");
    return OptionalProxy<T>(image, impl::elementOffset(offset, *array, i), &gate);
}

template<typename T>
OptionalProxy<const T> Buffer<OptionalProxy<T>>::operator[](LengthType i) const {
    assert(valid() && "Buffer<OptionalProxy> operator[] on stale handle - re-acquire after structural mutation");
    auto* array = resolve();
    assert(array != nullptr && "Buffer<OptionalProxy> operator[] on Image with no resident Array");
    if (array == nullptr) {
        return OptionalProxy<const T>{};
    }
    assert(i < array->length() && "Buffer<OptionalProxy> operator[] index out of range");
    return OptionalProxy<const T>(image, impl::elementOffset(offset, *array, i), &gate);
}

// May carry the sibling `ordinalToSlot` offset and the table's space for
// key-indexed presence. When the array is the `ids` member of a SlotMap the
// structural verbs run the schema-aware assign cascade (fresh ids,
// tombstones, slot-map maintenance); the handle holds no assigning state -
// the ordinal source is registered on the Image. Deliberately without a
// data cache: every read of the mutable id column resolves.

template<>
class Buffer<PersistentId> {
public:
    template<typename>
    friend class Buffer;

    using TValue = PersistentId;
    using TImage = ResidentImage*;

    Buffer() :
        image{nullptr},
        idsOffset{},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{} {
    }

    // Plain view for reference columns (ids assigned elsewhere): no slot
    // map, `has` is false.
    Buffer(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr) :
        image{image_},
        idsOffset{offset_},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{image_, offset_, parent} {
        impl::markDirty(image, idsOffset);
    }

    // The mutable id column holds no data cache: its child form seeds none.
    template<typename TOuterCached>
    N2IO_FORCE_INLINE Buffer(TImage image_,
                             AbsOffType offset_,
                             const GenerationGate& parent,
                             const char*,
                             const impl::DataCache<TOuterCached>&) :
        image{image_},
        idsOffset{offset_},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{image_, parent} {
        impl::markDirty(image, idsOffset);
    }

    // Slot-mapped view: `slotMapOffset_` is the sibling `ordinalToSlot`.
    Buffer(TImage image_,
           AbsOffType idsOffset_,
           AbsOffType slotMapOffset_,
           ObjectType objectType,
           const GenerationGate* parent = nullptr) :
        image{image_},
        idsOffset{idsOffset_},
        slotMapOffset{slotMapOffset_},
        space{impl::captureSpace(image_, objectType)},
        gate{image_, idsOffset_, parent} {
        impl::markDirty(image, idsOffset);
    }

    explicit operator bool() const {
        return image != nullptr && valid();
    }

    bool valid() const {
        return gate.valid(image, idsOffset, sizeof(Array<PersistentId>), slotMapOffset);
    }

    LengthType length() const {
        if (!valid()) {
            return LengthType{0};
        }
        auto* array = reinterpret_cast<const Array<PersistentId>*>(image->get(idsOffset));
        return array != nullptr ? array->length() : LengthType{0};
    }

    PersistentId* data() {
        if (!valid()) {
            return nullptr;
        }
        auto* array = reinterpret_cast<Array<PersistentId>*>(image->get(idsOffset));
        return array != nullptr ? array->data() : nullptr;
    }

    const PersistentId* data() const {
        if (!valid()) {
            return nullptr;
        }
        auto* array = reinterpret_cast<const Array<PersistentId>*>(image->get(idsOffset));
        return array != nullptr ? array->data() : nullptr;
    }

    PersistentId& operator[](LengthType i) {
        assert(valid() && "Buffer<PersistentId> operator[] on stale handle - re-acquire after structural mutation");
        PersistentId* d = data();
        assert(d != nullptr && "Buffer<PersistentId> operator[] on Image with no resident Array");
        N2IO_ASSUME_TRUE(d != nullptr);
        assert(i < length() && "Buffer<PersistentId> operator[] index out of range");
        return d[i];
    }

    const PersistentId& operator[](LengthType i) const {
        assert(valid() && "Buffer<PersistentId> operator[] on stale handle - re-acquire after structural mutation");
        const PersistentId* d = data();
        assert(d != nullptr && "Buffer<PersistentId> operator[] on Image with no resident Array");
        N2IO_ASSUME_TRUE(d != nullptr);
        assert(i < length() && "Buffer<PersistentId> operator[] index out of range");
        return d[i];
    }

    PersistentId* begin() {
        return data();
    }

    PersistentId* end() {
        return data() + length();
    }

    const PersistentId* cbegin() const {
        return data();
    }

    const PersistentId* cend() const {
        return data() + length();
    }

    const PersistentId* begin() const {
        return cbegin();
    }

    const PersistentId* end() const {
        return cend();
    }

    bool has(PersistentId id) const {
        if (image == nullptr) {
            return false;
        }
        if (!valid()) {
            return false;
        }
        if (slotMapOffset == kNoSlotMapOffset) {
            return false;
        }
        if (id.space() != space) {
            return false;
        }
        return pageCache.slotOf(image, slotMapOffset, id.ordinal()) != kInvalidSlot;
    }

    // `has(id)`'s primitive with the slot exposed, so callers can hoist the
    // lookup out of an inner loop and reuse it across sibling columns;
    // kInvalidSlot wherever `has` would be false.
    LengthType slot(PersistentId id) const {
        if (image == nullptr) {
            return kInvalidSlot;
        }
        if (!valid()) {
            return kInvalidSlot;
        }
        if (slotMapOffset == kNoSlotMapOffset) {
            return kInvalidSlot;
        }
        if (id.space() != space) {
            return kInvalidSlot;
        }
        return pageCache.slotOf(image, slotMapOffset, id.ordinal());
    }

    // Grow assigns fresh ids, shrink tombstones ordinals (slot-map-bound);
    // a plain view just grows. Refused when the assign preflight finds too
    // few fresh ordinals.
    bool resize(LengthType newLength, Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<PersistentId>::resize on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (propagation == Propagation::Off && length() == newLength) {
            return true;
        }
        const LengthType one = newLength;
        const OperationResult result = image->resize(idsOffset, &one, LengthType{1u}, propagation);
        idsOffset = result.targetOffset;
        gate.recapture(image);
        return result.applied;
    }

    // Slot-map-bound: fresh PersistentIds are assigned into the span (read
    // them from the span after success) and `ordinalToSlot` is repointed for
    // every shifted survivor, so PIDs held anywhere keep resolving. Plain
    // view: zero elements, ordinal counter untouched.
    bool insert(LengthType index, LengthType numElements = 1u, Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<PersistentId>::insert on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->insert(idsOffset, index, numElements, propagation);
        idsOffset = result.targetOffset;
        gate.recapture(image);
        return result.applied;
    }

    // Slot-map-bound: the victims' ordinals are tombstoned (never reused) -
    // references to them resolve to kInvalidSlot from now on. Capture the
    // victims (reference scrubbing, undo records) BEFORE the call.
    bool remove(LengthType index, LengthType numElements = 1u, Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<PersistentId>::remove on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->remove(idsOffset, index, numElements, propagation);
        idsOffset = result.targetOffset;
        gate.recapture(image);
        return result.applied;
    }

    // Identity-preserving: the ids travel with their entries - no assign, no
    // tombstone.
    bool move(LengthType fromIndex, LengthType toIndex, LengthType numElements, Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<PersistentId>::move on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->move(idsOffset, fromIndex, idsOffset, toIndex, numElements, propagation);
        idsOffset = result.targetOffset;
        gate.recapture(image);
        return result.applied;
    }

    bool move(LengthType fromIndex,
              Buffer* target,
              LengthType toIndex,
              LengthType numElements,
              Propagation propagation = Propagation::On) {
        if (target == nullptr) {
            return false;
        }
        assert(valid() && "Buffer<PersistentId>::move on stale handle - re-acquire after structural mutation");
        assert(target->valid() && "Buffer<PersistentId>::move target on stale handle - re-acquire after structural mutation");
        if (!valid() || !target->valid()) {
            return false;
        }
        if (image != target->image) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->move(idsOffset, fromIndex, target->idsOffset, toIndex, numElements, propagation);
        if (target->idsOffset == idsOffset) {
            idsOffset = result.targetOffset;
            target->idsOffset = idsOffset;
            gate.recapture(image, &target->gate);
        }
        return result.applied;
    }

    // The copies get FRESH PersistentIds.
    bool copy(LengthType srcIndex, LengthType dstIndex, LengthType numElements, Propagation propagation = Propagation::On) {
        assert(valid() && "Buffer<PersistentId>::copy on stale handle - re-acquire after structural mutation");
        if (!valid()) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->copy(idsOffset, srcIndex, idsOffset, dstIndex, numElements, propagation);
        idsOffset = result.targetOffset;
        gate.recapture(image);
        return result.applied;
    }

    bool copy(LengthType srcIndex,
              Buffer* target,
              LengthType dstIndex,
              LengthType numElements,
              Propagation propagation = Propagation::On) {
        if (target == nullptr) {
            return false;
        }
        assert(valid() && "Buffer<PersistentId>::copy on stale handle - re-acquire after structural mutation");
        assert(target->valid() && "Buffer<PersistentId>::copy target on stale handle - re-acquire after structural mutation");
        if (!valid() || !target->valid()) {
            return false;
        }
        if (image != target->image) {
            return false;
        }
        if (numElements == 0u) {
            return true;
        }
        const OperationResult result = image->copy(idsOffset, srcIndex, target->idsOffset, dstIndex, numElements, propagation);
        if (target->idsOffset == idsOffset) {
            idsOffset = result.targetOffset;
            target->idsOffset = idsOffset;
            gate.recapture(image, &target->gate);
        }
        return result.applied;
    }

private:
    ResidentImage* image;
    AbsOffType idsOffset;
    AbsOffType slotMapOffset;
    mutable impl::SlotMapPageCache pageCache;
    IdSpace space;
    GenerationGate gate;
};

template<>
class Buffer<const PersistentId> {
public:
    template<typename>
    friend class Buffer;

    using TValue = const PersistentId;
    using TImage = const ResidentImage*;

    Buffer() :
        image{nullptr},
        idsOffset{},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{} {
    }

    Buffer(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr) :
        image{image_},
        idsOffset{offset_},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{image_, offset_, parent} {
        impl::markDirty(image, idsOffset);
    }

    template<typename TOuterCached>
    N2IO_FORCE_INLINE Buffer(TImage image_,
                             AbsOffType offset_,
                             const GenerationGate& parent,
                             const char* header,
                             const impl::DataCache<TOuterCached>& outerDataCache) :
        image{image_},
        idsOffset{offset_},
        slotMapOffset{kNoSlotMapOffset},
        space{},
        gate{image_, parent} {
        impl::markDirty(image, idsOffset);
        dataCache.seed(header, outerDataCache);
    }

    Buffer(TImage image_,
           AbsOffType idsOffset_,
           AbsOffType slotMapOffset_,
           ObjectType objectType,
           const GenerationGate* parent = nullptr) :
        image{image_},
        idsOffset{idsOffset_},
        slotMapOffset{slotMapOffset_},
        space{impl::captureSpace(image_, objectType)},
        gate{image_, idsOffset_, parent} {
        impl::markDirty(image, idsOffset);
    }

    // Read-only view of a mutable handle (same binding, captured
    // generations included). Spelled out because the two PersistentId
    // specializations are unrelated types - the primary template's
    // IsCompatible converting constructors do not exist here.
    Buffer(const Buffer<PersistentId>& src) :
        image{src.image},
        idsOffset{src.idsOffset},
        slotMapOffset{src.slotMapOffset},
        space{src.space},
        gate{src.gate} {
    }

    explicit operator bool() const {
        return image != nullptr && valid();
    }

    bool valid() const {
        return gate.valid(image, idsOffset, sizeof(Array<PersistentId>), slotMapOffset);
    }

    LengthType length() const {
        if (dataCache.valid()) {
            return dataCache.resolved.length;
        }
        return resolve().length;
    }

    const PersistentId* data() const {
        if (dataCache.valid()) {
            return dataCache.resolved.base;
        }
        return resolve().base;
    }

    const PersistentId& operator[](LengthType i) const {
        assert(valid() && "Buffer<const PersistentId> operator[] on stale handle - re-acquire after structural mutation");
        const PersistentId* d = data();
        assert(d != nullptr && "Buffer<const PersistentId> operator[] on Image with no resident Array");
        N2IO_ASSUME_TRUE(d != nullptr);
        assert(i < length() && "Buffer<const PersistentId> operator[] index out of range");
        return d[i];
    }

    const PersistentId* cbegin() const {
        return data();
    }

    const PersistentId* cend() const {
        return data() + length();
    }

    const PersistentId* begin() const {
        return cbegin();
    }

    const PersistentId* end() const {
        return cend();
    }

    bool has(PersistentId id) const {
        if (image == nullptr) {
            return false;
        }
        if (!valid()) {
            return false;
        }
        if (slotMapOffset == kNoSlotMapOffset) {
            return false;
        }
        if (id.space() != space) {
            return false;
        }
        return pageCache.slotOf(image, slotMapOffset, id.ordinal()) != kInvalidSlot;
    }

    LengthType slot(PersistentId id) const {
        if (image == nullptr) {
            return kInvalidSlot;
        }
        if (!valid()) {
            return kInvalidSlot;
        }
        if (slotMapOffset == kNoSlotMapOffset) {
            return kInvalidSlot;
        }
        if (id.space() != space) {
            return kInvalidSlot;
        }
        return pageCache.slotOf(image, slotMapOffset, id.ordinal());
    }

private:
    N2IO_NO_INLINE impl::CachedSpan<const PersistentId> resolve() const {
        if (!valid()) {
            return {nullptr, LengthType{0}};
        }
        auto* array = reinterpret_cast<const Array<PersistentId>*>(image->get(idsOffset));
        if (array == nullptr) {
            return {nullptr, LengthType{0}};
        }
        const impl::CachedSpan<const PersistentId> span{array->data(), array->length()};
        dataCache.capture(image, idsOffset, span);
        return span;
    }

    TImage image;
    AbsOffType idsOffset;
    AbsOffType slotMapOffset;
    mutable impl::SlotMapPageCache pageCache;
    IdSpace space;
    GenerationGate gate;
    mutable impl::DataCache<impl::CachedSpan<const PersistentId>> dataCache;
};

}  // namespace n2io
