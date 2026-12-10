// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Macros.h"
#include "n2io/Streaming.h"
#include "n2io/TypeDefs.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstddef>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// Per-Image trait bits: fixed at construction, tested with
// `(residentImage->traits() & traits::*) != 0`. Bit space independent from
// the per-Unit `flags::*`.
namespace traits {
// Bytes can be mutated in place. When clear, mutation verbs refuse or
// assert and save writes verbatim instead of cleaning in memory.
constexpr FlagsType Mutable = 1u << 1;

// Evicted Unit bytes can be brought back via fetch(). When clear, evict()
// is lossy.
constexpr FlagsType Reloadable = 1u << 0;
}  // namespace traits

// Unit.h includes Image.h; forward-declared to break the cycle.
class Enumerator;

struct ImageFilter;

enum class UnitStatus : std::uint8_t {
    Ready,      // bytes resident; accessors return data.
    Unfetched,  // slot exists; bytes not loaded; no fetch in flight.
    Pending,    // fetch in flight; callback not yet fired.
    Discarded   // no slot for this Unit (filtered out / never present).
};

// The verdict of one fetch call, one filter that may admit many units.
enum class FetchStatus : std::uint8_t {
    Issued,   // reads issued; `cb` answers them.
    Ready,    // nothing to read: each unit admitted is Ready, or the backing always resident.
    Pending,  // each unit admitted that is not Ready is in flight under an earlier fetch.
    Refused   // nothing read: no manifest, a unit to read and no source, or one past the allocator's ceiling.
};

// Byte store + identity. `Array<T>` / `Pointer<T>` reads resolve directly
// through `image->get(offset)` - no schema walk; mutation dispatches
// through the schema-bound verbs below.
//
// Cross-COLUMN edit policy for structural verbs on a declared parallel
// column. On (the Buffer-tier default): the edit applies to the whole
// ENTRY across the unit's declared table - every declared column gets the
// same slot-positional edit and the SlotMap id is assigned (grow) /
// tombstoned (shrink) by the engine, all-or-nothing. Off: this array only;
// the caller owns table consistency and may only TRANSIT inconsistent
// states (load validation rejects a persisted mismatch). On an undeclared
// array the two are identical.
//
// Propagation is WITHIN one unit - distinct from the DependsOn edges
// (cross-UNIT load dependencies).
enum class Propagation : std::uint8_t {
    On,
    Off,
};

// One edit a unit's frontier remembers: the generation it reached and the
// bytes it advanced over, in the store offsets of that moment.
struct FrontierEdit {
    std::uint64_t generation;
    AbsOffType from;
    AbsOffType to;
};

// Frontier depth. Every operation since the last whole-unit edit keeps its
// exact entry while the frontier has room (a covered entry is popped, not
// kept); a whole-unit edit folds every entry into one bottom entry over
// every offset, so every capture older than it refuses wherever it is
// bound. Overflow merges the two oldest entries ABOVE the bottom one into
// the smaller `from`, the larger `to` and the younger generation, so after
// an overflow the frontier holds the bottom entry, one merged entry and at
// least kFrontierDepth - 2 exact recent operations: the merged entry
// coarsens only the captures taken between the merged pair, and no capture
// ever expires by age.
constexpr std::uint32_t kFrontierDepth = 8u;

// One unit's generation: `frontier` holds `numAdvances` of its advances, oldest
// first.
// The entries newer than a capture give the exact minimum
// `from` and maximum `to` of the advances since it (conservative only
// across a merge): the handle rule's range. One public operation (cascades and
// re-entrant maintenance included) is one `scope`: its edits merge into
// one entry carrying the operation's whole range.
struct UnitGeneration {
    std::uint64_t generation;
    std::uint64_t scope;
    FrontierEdit frontier[kFrontierDepth];
    std::uint32_t numAdvances;
};

// Verdict of one Image operation: `applied`, or refused with nothing
// mutated; `targetOffset`, the offset the caller addressed, where it lies
// after the operation. A Propagation::On cascade through one list of a
// keyed entry re-lays the entry's anchor group and can move the edited
// array's header; move and copy name the destination. A pointer slot never
// moves, so allocate and deallocate report it unchanged, as does every
// refusal.
struct OperationResult {
    bool applied;
    AbsOffType targetOffset;
};

// Clients that only need byte access hold `Image*`; concrete backings
// derive from `ResidentImage` below. An interface declares: every member
// is pure, a backing implements each one, and a refusal is the backing's
// own verdict, never inherited.
N2IO_IGNORE_WEAK_VTABLES_PUSH
class Image {
public:
    virtual ~Image() = default;

    // The extent of the image's offsets. A Streaming backing counts every
    // unit of its manifest, resident or not.
    virtual SizeType size() const = 0;

    // The byte at `offset`. A Streaming backing answers nullptr for an
    // offset of a unit that is not resident, and the bytes behind the one
    // it answers run on to the end of that unit, or of the manifest, alone.
    virtual char* get(AbsOffType offset) = 0;
    virtual const char* get(AbsOffType offset) const = 0;

    // Byte-level grow; grown bytes read as zero - the canonical-bytes
    // contract of every mutation rests on it (a region rebuild builds into
    // the grown tail as is). Read-only impls assert.
    virtual void resize(SizeType newSize) = 0;

    // Secure `capacity` bytes BEFORE a mutation writes its first header, so
    // growth is settled before any offset is patched over the old store.
    // False when the host cannot address the capacity. Read-only impls
    // refuse.
    virtual bool reserve(SizeType capacity) = 0;

    // Lay out the array subtree rooted at `offset` from a declared-order
    // length stream in one structural transaction.
    //   numLengths == 1: {newLength} - resize this array only; kept entries keep
    //     their interior shapes, dropped entries' payloads and pointer
    //     targets are reclaimed, new entries start empty.
    //   numLengths > 1: {outerLength, inner lengths...} - reshape the whole
    //     subtree, one stream entry per Array met in DFS-preorder over the
    //     NEW shape. The stream's reach ends at Pointers and SlotMaps:
    //     pointer targets keep their interior shape verbatim; slot-map
    //     columns are never reshaped by a stream. Kept prefixes preserved
    //     at every level; new bytes zero.
    // Refused (nothing mutated) when the backing is not mutable, no schema
    // recognises the target, the stream does not tally with the shape, or
    // a multi-entry stream lives inside this image's own bytes (reserve and
    // the rebuild would move it under the read).
    virtual OperationResult resize(AbsOffType offset,
                                   const LengthType* lengths,
                                   LengthType numLengths,
                                   Propagation propagation = Propagation::On) = 0;

    // Open `numElements` element slots at `index` (elements shift, order kept);
    // every payload / pointer target of a shifted element moves with it in
    // one structural transaction. On a SlotMap `ids` column fresh
    // PersistentIds are assigned into the new slots and `ordinalToSlot` is
    // rewritten for every shifted survivor; plain arrays get zero elements.
    // `insert(length, n)` == grow-by-n resize. Applied when the edit ran
    // (the new span is laid out and safe to access); refused (nothing
    // mutated) when the backing is not mutable, no schema recognises the
    // target, `numElements == 0`, `index > length`, or a fresh ordinal is
    // unavailable. A zero count is refused here, not applied - the Buffer
    // tier resolves it as a successful no-op BEFORE dispatching.
    virtual OperationResult insert(AbsOffType offset,
                                   LengthType index,
                                   LengthType numElements,
                                   Propagation propagation = Propagation::On) = 0;

    // insert's inverse: delete [index, index + numElements), survivors shift down
    // in order; the removed elements' payloads and pointer targets are
    // reclaimed canonically. On a SlotMap `ids` column the victims'
    // ordinals are tombstoned (never reused) and `ordinalToSlot` rewritten
    // for the shifted survivors. `remove(length - n, n)` == shrink-by-n
    // resize. Refused (nothing mutated) when the backing is not mutable, no
    // schema recognises the target, `numElements == 0`, or the span exceeds the
    // array.
    virtual OperationResult remove(AbsOffType offset,
                                   LengthType index,
                                   LengthType numElements,
                                   Propagation propagation = Propagation::On) = 0;

    // Relocate [srcIndex, srcIndex + numElements) of the column at srcOffset so
    // its first element lands at dstIndex in the column at dstOffset. Two
    // modes selected by the offsets:
    //   * srcOffset == dstOffset: in-place reorder - displaced elements
    //     shift by `numElements` the other way, order otherwise preserved;
    //     `srcIndex == dstIndex` is an applied no-op on any target the
    //     refusal set below admits.
    //   * distinct units: the span lands in the SAME declared column (any
    //     row of it) of ANOTHER unit of the same (type, version) family.
    // Identity-PRESERVING either way - nothing is assigned or tombstoned:
    // on a SlotMap `ids` column the PersistentIds travel with their entries
    // (in-unit: `ordinalToSlot` repointed for every displaced survivor;
    // cross-unit: adopted by the destination's map, tombstoned in the
    // source's - ordinals are fragment-scoped, so the ids stay valid).
    // Under Propagation::On on a parallel group - a declared table, a keyed
    // entry's group, an anchor group of a unit or a record - the whole
    // ENTRIES move: every member's span, a Matrix member's row blocks under
    // its rows anchor or every row's cells at those columns under its
    // columns anchor. Refused (nothing mutated) when the backing is not
    // mutable, no schema recognises the target, `numElements == 0`
    // (chain-onward, as insert), the span / destination is out of range,
    // the offsets name different columns (two distinct offsets inside ONE
    // unit included), the target is a Matrix itself under Propagation::On
    // (the axis is ambiguous; edit through an anchor), or - cross-unit -
    // the (type, version) differ, a group is diverged under Propagation::On
    // or a Matrix member's other axis differs between the two sides (a row
    // carries width cells, a column rows cells). An applied move advances
    // the per-unit generations of the units whose entries relocated - in place from the
    // first displaced entry's slot, min(srcIndex, dstIndex): through slot
    // max(srcIndex, dstIndex) + numElements for payload-free elements, through
    // the column's region end for records with nested payloads, whose
    // region re-lays from that entry on, and over a Matrix member's whole
    // cell list; the entries before it, slots and payloads, are untouched;
    // cross-unit from the leaving index in the source and the landing index
    // in the destination - and of the units whose starts shifted (whole): a
    // handle refuses when its bound bytes lie inside those ranges and keeps
    // validating outside them.
    virtual OperationResult move(AbsOffType srcOffset,
                                 LengthType srcIndex,
                                 AbsOffType dstOffset,
                                 LengthType dstIndex,
                                 LengthType numElements,
                                 Propagation propagation = Propagation::On) = 0;

    // DUPLICATE [srcIndex, srcIndex + numElements) at dstIndex, sources intact -
    // same two modes as `move`, over the same parallel groups. Identities
    // never duplicate: under Propagation::On the whole entries copy with
    // FRESH PersistentIds assigned on a declared table's ids column and
    // every other member's content carried - an anchor's values verbatim, a
    // Matrix member's row blocks or every row's cells at the copied
    // columns. Refused (nothing mutated) on `move`'s refusal set plus
    // ordinal exhaustion.
    virtual OperationResult copy(AbsOffType srcOffset,
                                 LengthType srcIndex,
                                 AbsOffType dstOffset,
                                 LengthType dstIndex,
                                 LengthType numElements,
                                 Propagation propagation = Propagation::On) = 0;

    // allocate's inverse: null the Pointer at `pointerOffset` and reclaim
    // its target subtree canonically (the unit byte-matches one that never
    // allocated). Refused (nothing mutated) when the backing is not mutable
    // or no schema recognises the owning unit; on a mutable backing the
    // caller may then null the field alone - a compact under a schema
    // declaring the unit reclaims that orphan wherever it lies.
    virtual OperationResult deallocate(AbsOffType pointerOffset) = 0;

    // Grow the unit containing `pointerOffset` by `bytes` - at the target's
    // declared-order position when a schema layer declares the unit (the
    // bytes behind it shift, sibling offsets are patched, nested `Array<U>`
    // / `Pointer<U>` relOffsets get their sentinels), at the unit's tail
    // when none does (a compact under a schema declaring the unit lays it
    // out) - and link the new region as the Pointer's target, atomic from
    // the caller's view. Refused (nothing mutated) when the backing is not
    // mutable, `bytes` is 0 or the growth is refused.
    virtual OperationResult allocate(AbsOffType pointerOffset, SizeType bytes) = 0;

    // Identity stamped on every unit this image creates and every
    // PersistentId it assigns; the wire authority is
    // `ImageHeader::databaseId`. Setters are internal (`ImageImpl`) and
    // stamp-only - they can desync the IndexTable from the cached identity;
    // post-construction identity changes go through `n2io::remap`.
    virtual DatabaseId databaseId() const = 0;
    virtual AssetId assetId() const = 0;
    virtual FragmentId fragmentId() const = 0;

    // Schema-dispatch chain, walked in install order; the first dispatcher
    // that applies the operation answers it. A chain rather than one baked-in
    // schema so extensions compose: a mutable backing dispatches through
    // its own schema first, then through the chain. Every backing keeps
    // the chain (read-only / streaming dispatch nothing through it); a
    // dispatcher sits on one image at a time.
    virtual void installSchemaDispatch(class SchemaDispatch* dispatch) = 0;
    virtual void uninstallSchemaDispatch(class SchemaDispatch* dispatch) = 0;

    // `sink->visit` once per installed dispatcher, in install order, until
    // it returns false. The visited dispatcher - it alone - may be
    // uninstalled, or moved to another image, from inside `visit`. A null
    // sink is refused: false, nothing visited.
    virtual bool enumerateSchemaDispatches(class SchemaDispatchSink* sink) const = 0;

    // Mark the unit covering `someOffset` Dirty.
    virtual void dirty(AbsOffType someOffset) = 0;

    // Mutation tracking, two tiers:
    //
    // - The GLOBAL generation advances on every structural mutation
    //   of a Mutable backing (resize, allocate, evict, insert, compact,
    //   remap) and on its clean that re-hashed a unit, on a Streaming
    //   backing's init and on its eviction of a unit that has no cell (an
    //   allocator ceiling below one cell): on a Mutable backing the
    //   staleness key for cached base pointers (any mutation may reallocate
    //   the byte store), and on every backing the verdict of a handle bound
    //   where no per-unit cell applies.
    // - The PER-UNIT generations advance over the whole unit when its START
    //   shifts in the byte stream (a size change in an earlier unit,
    //   eviction, remap), its IndexTable entry moves, a clean re-hashes it
    //   or a Streaming backing evicts it or runs `init`, and over exactly
    //   the bytes an edit inside the unit moved or dropped. A unit a
    //   Streaming backing fetches advances nothing: its landing moves no
    //   offset. A backing that is not Mutable moves or drops a resident
    //   unit's bytes by nothing else, so a pointer into a unit holds there
    //   while the unit's cell stands.
    //   Every handle into a unit gates on its unit's
    //   generation by position: it survives the interior edits of its unit
    //   that leave its bound bytes in place, the edits of other units and
    //   a clean that re-hashed other units alone.
    //
    // A handle captures the relevant value at construction. A global
    // mismatch retires a handle that captured no per-unit generation; a
    // per-unit mismatch starts the positional validation, which re-captures
    // a handle whose bound bytes lie outside the advances it missed and
    // retires one whose bytes lie inside.
    //
    // Reads live here so handles holding only `Image*` gate without a
    // downcast. Engine-only mutators (`nextGeneration`) live on `ImageImpl`;
    // `dirty`, the dispatch installers and the per-unit advancers stay
    // public because their callers reach the image through this pointer.
    virtual std::uint64_t generation() const = 0;

    // Stable address of the counter `generation()` reads, so a Buffer can
    // recheck a cached base with a raw load instead of a virtual call.
    // Non-null only for mutable backings.
    virtual const std::uint64_t* generationCell() const = 0;

    // Stable address of the PER-UNIT generation for the unit containing
    // `offset`, found by a search of the IndexTable; nothing is written.
    // Addresses live for the image's lifetime. A unit keeps its cell until
    // an edit moves its IndexTable entry (the insertion or the eviction of
    // a unit sorted ahead of it, a whole-store relayout); a cell comes to
    // serve another unit only past a whole advance, so every capture taken
    // before it refuses for good. A Streaming backing's units keep their
    // cells, resident or not, until init. Null when the backing keeps no
    // per-unit generations (ReadOnly), none for this unit, or `offset` lies
    // outside every unit (e.g. the manifest).
    virtual const UnitGeneration* unitGenerationCell(AbsOffType offset) const = 0;

    // The per-unit advancer, called by the engine on PRE-patch offsets:
    // every unit intersecting the store bytes [from, to) advances over
    // the intersection (a splice at `at` reports [at, store end): the
    // owner's tail and every unit behind it, whole); a zero-size unit whose
    // start lies in [from, to] may be re-based by a splice there and
    // advances whole although it owns none of the bytes - the one case an
    // otherwise empty range advances. A non-empty range from
    // offset 0 - which no unit owns: the header and IndexTable sit there -
    // is a whole-store relayout (remap, a checkpoint restore, a swap) and
    // advances every cell whole, indexed or not; it is reported over a
    // table that stands, whose length the cells then cover.
    virtual void nextUnitGenerations(AbsOffType from, AbsOffType to) = 0;
};

class ResidentImage;

// A unit-level insert's verdict over the units it names - every one of
// them placed, or none and why no schema could place them. UnknownType and
// PredatesDeclaration fall through to the next dispatcher and the chain
// reports the stronger of the two (a layer that declares the type beats
// one that does not); the others end it. A refusal mutates nothing: every
// named unit is judged before the first byte moves.
enum class UnitInsertStatus : std::uint8_t {
    Inserted,
    Present,              // an identity already exists, or is named twice: a duplicate would break the IndexTable's uniqueness
    UnknownType,          // no declared unit of a named type
    PredatesDeclaration,  // a named type is declared, but every declaration enters above the key's fileVersion
    Unordered,            // a key sorts before its predecessor: the list is not in sortUnitKeys<TSchema> order
    NotMutable,
    Unaddressable,  // the host cannot address the store the units need
};

// Schema-aware dispatcher: forwards the verbs to the `n2io::*<TSchema>`
// engines. `ReadWriteImage<T>` ships a private self dispatcher; extension
// dispatchers forward to their own TSchema. No allocations on the dispatch
// path. A hook declines - applied = false with the addressed offset
// unmoved - and the next dispatcher answers.
class SchemaDispatch {
public:
    SchemaDispatch() = default;
    virtual ~SchemaDispatch() = default;

    // The chain links name this object.
    SchemaDispatch(const SchemaDispatch&) = delete;
    SchemaDispatch& operator=(const SchemaDispatch&) = delete;
    SchemaDispatch(SchemaDispatch&&) = delete;
    SchemaDispatch& operator=(SchemaDispatch&&) = delete;

    // Unit insertion: `units[0, numUnits)` name (type, fileVersion, id)
    // coordinates - a UnitKey's `version` is the fileVersion the
    // declaration is resolved against ("highest-leq"), not a UnitVersion -
    // in the table order sortUnitKeys<TSchema> leaves a list in (a list
    // out of it is Unordered), and land through one IndexTable growth and
    // one byte move. All or nothing: a key this schema does not declare
    // refuses the whole list with UnknownType / PredatesDeclaration so the
    // next dispatcher can answer it whole.
    virtual UnitInsertStatus onUnitsMissing(ResidentImage* image, const UnitKey* units, LengthType numUnits) = 0;

    virtual OperationResult onResize(ResidentImage* image,
                                     AbsOffType offset,
                                     const LengthType* lengths,
                                     LengthType numLengths,
                                     Propagation propagation) = 0;

    // Element-span operations (unit-level insertion is onUnitsMissing's).
    virtual OperationResult onInsert(ResidentImage* image,
                                     AbsOffType offset,
                                     LengthType index,
                                     LengthType numElements,
                                     Propagation propagation) = 0;

    virtual OperationResult onRemove(ResidentImage* image,
                                     AbsOffType offset,
                                     LengthType index,
                                     LengthType numElements,
                                     Propagation propagation) = 0;

    virtual OperationResult onMove(ResidentImage* image,
                                   AbsOffType srcOffset,
                                   LengthType srcIndex,
                                   AbsOffType dstOffset,
                                   LengthType dstIndex,
                                   LengthType numElements,
                                   Propagation propagation) = 0;

    virtual OperationResult onCopy(ResidentImage* image,
                                   AbsOffType srcOffset,
                                   LengthType srcIndex,
                                   AbsOffType dstOffset,
                                   LengthType dstIndex,
                                   LengthType numElements,
                                   Propagation propagation) = 0;

    // `Image::allocate` through the layer declaring the unit; refused when
    // the dispatcher's schema does not declare the unit or the growth was
    // refused.
    virtual OperationResult onAllocate(ResidentImage* image, AbsOffType pointerOffset, SizeType bytes) = 0;

    virtual OperationResult onDeallocate(ResidentImage* image, AbsOffType pointerOffset) = 0;

private:
    // The installed chain's link and owner, written by the image alone.
    friend class ImageImpl;
    SchemaDispatch* nextInstalled{nullptr};
    const Image* installedOn{nullptr};
};

class SchemaDispatchSink {
public:
    virtual ~SchemaDispatchSink() = default;

    // `dispatch` is an installed dispatcher the image hands out, never null.
    virtual bool visit(SchemaDispatch* dispatch) = 0;
};

// Per-Image residency surface; concrete backings mix it in via
// `ResidentImage`.
class Residency {
public:
    virtual ~Residency() = default;

    // Residency and flags - persistent and runtime bits as the IndexTable
    // holds them - by full coordinate within this image's (assetId,
    // fragmentId) partition; `Discarded` and no bit when no Index entry
    // exists. Version is part of the coordinate because the IndexTable key
    // is (type, version, assetId, fragmentId, id): distinct UnitDef
    // versions are distinct entries and fetch / evict / save operate per
    // version.
    virtual UnitStatus status(UnitType type, VersionType version, UnitId id) const = 0;
    virtual FlagsType flags(UnitType type, VersionType version, UnitId id) const = 0;

    // Residency and flags of the entry at IndexTable slot `slot`, of any
    // partition, a slot the table holds.
    virtual UnitStatus status(LengthType slot) const = 0;
    virtual FlagsType flags(LengthType slot) const = 0;

    // The stream offset of the entry at slot `slot`, of any partition, a
    // slot the table holds: a Unit handle is its one reader.
    virtual AbsOffType streamOffset(LengthType slot) const = 0;

    // The sizes of the Ready units together: on a Streaming backing a
    // tally kept where a unit lands and where it is evicted, on the others
    // a walk of the table.
    virtual std::uint64_t residentSize() const = 0;

    virtual FlagsType traits() const = 0;

    // Non-virtual view of `traits()`, resolved ONCE at construction: the
    // Buffer / Proxy data-cache hot path queries immutability per handle,
    // and a drain constructs thousands of short-lived handles over one
    // image. Resolving at construction (not lazily) keeps THIS accessor
    // race-free under shared concurrent readers with no synchronization -
    // `cachedTraits_` is written before the object is published and only
    // read thereafter.
    FlagsType traitsCached() const {
        return cachedTraits_;
    }

    // Async prefetch: a streaming backing reads each unit `filter` admits
    // (nullptr admits every unit) that is neither Ready nor in flight through
    // its RangedByteSource; a unit an earlier fetch is reading is not read
    // again, and this fetch is owed nothing for it. The other backings read
    // nothing and answer Ready. `cb` fires if and only if the call
    // answers Issued, exactly once, possibly before fetch returns: with Done
    // only if each of its reads landed, else the answer of the first that
    // did not, and `bytesRead` the bytes they landed; `token` cancels them.
    // A streaming read that does not land leaves its unit's memory with the
    // image: its next fetch reads into it again if it asks for the unit, and
    // its next fetch or evict returns it otherwise. Once no unit of a
    // streaming backing reports Pending its owning thread may destroy the
    // image or initialise it again, inside a `cb` fired on that thread too;
    // a `cb` fired on another thread may still be running then, and reads
    // the image only before that destruction or initialisation.
    virtual FetchStatus fetch(const ImageFilter* filter, ReadCallback cb, void* userData, CancelToken token) = 0;

    // Drop residency for every Unit passing `filter` (nullptr = all);
    // returns the count of resident units dropped. ReadWriteImage: physical
    // - payload bytes removed in place, Index entry removed, downstream
    // `Index::ptr` patched; no survivor is marked Dirty, and the slots the
    // table gave up stay slack until a save, clean or compact reclaims them,
    // so until then the bytes are not canonical though no entry says so: a
    // host learns that from the entries' offsets against the image's size,
    // not from a Unit's flag. Once they are reclaimed the slack is gone and
    // the manifest hash holds.
    // StreamingImage: the unit's memory returned to
    // the allocator, slot stays as a re-fetch handle (Unfetched); a unit
    // whose read is in flight is not counted and its read lands nothing -
    // it ends Unfetched and its reading fetch answers Cancelled - unless a
    // later fetch that is not refused admits the unit before the read
    // settles: the read then lands as it answers.
    // ReadOnly: 0 - the caller owns the bytes.
    virtual std::size_t evict(const ImageFilter* filter) = 0;

    // Release backing resources (e.g. the RangedByteSource). Resident bytes
    // stay valid; a later fetch with a unit to read answers Refused.
    virtual void release() = 0;

    // Yield each Unit in this image's partition to `sink`; a null sink is
    // refused: false, nothing visited.
    virtual bool enumerate(Enumerator* sink) = 0;

protected:
    explicit Residency(FlagsType resolvedTraits) :
        cachedTraits_{resolvedTraits} {
    }

private:
    FlagsType cachedTraits_;
};

// Concurrency contract, per backing:
//   - ReadOnlyImage: safe for concurrent readers, each through handles
//     of its own - no const path of the image writes.
//   - ReadWriteImage: the same while no thread edits it - no const path
//     of the image writes, nor do enumerate, fetch and release. An edit -
//     any other non-const call, the acquisition of a read-write handle
//     included (it marks its unit Dirty) - excludes every other access,
//     reads included; the caller serializes it.
//   - StreamingImage: every entry point that reads or writes what a
//     completion writes locks internally - status, flags, residentSize,
//     get, init, fetch, evict and destruction - and the same lock
//     serializes a reader thread against the owner's fetch and evict,
//     which write the same fields; every reader of an entry's residency
//     asks it of status first. enumerate reads of an entry only what
//     init alone writes, and so must a caller reading the manifest's
//     bytes ahead of a Ready answer. Concurrent use is safe subject to
//     the owner-thread rules in its header.
// The generation counters are not cross-thread synchronization: plain
// unordered accesses, valid only under the contract above. A read through
// a handle of a StreamingImage concurrent with its unit's eviction or with
// init is undefined - it may reach a block already returned - and the
// caller excludes them.
class ResidentImage : public Image, public Residency {
protected:
    explicit ResidentImage(FlagsType resolvedTraits) :
        Residency(resolvedTraits) {
    }
};
N2IO_IGNORE_WEAK_VTABLES_POP

}  // namespace n2io
