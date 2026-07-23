# FGpuTlsfAllocator

A Two-Level Segregated Fit (TLSF) suballocator for a single GPU memory range whose bytes are
**not CPU-addressable**. It hands out byte offsets into that range in O(1) and supports
compaction (resize/defrag) by emitting GPU copy operations for the caller to execute.

- Header: `Engine/Source/Runtime/RHI/Public/GpuTlsfAllocator.h`
- Impl: `Engine/Source/Runtime/RHI/Private/GpuTlsfAllocator.cpp`
- GPU copy pass: `Engine/Source/Runtime/RenderCore/{Public,Private}/GpuTlsfCopyPass.*`, `Engine/Shaders/Private/GpuTlsfCopy.usf`

This document explains how the allocator works and, in the final section, where it deliberately
departs from the canonical TLSF paper (Masmano, Ripoll, Crespo & Real, *"TLSF: a New Dynamic
Memory Allocator for Real-Time Systems"*, ECRTS 2004) and the widely-used reference
implementation by Matthew Conte.

Author: Graham Wihlidal

---

## 1. What TLSF is

TLSF keeps free blocks in **segregated free lists** indexed by size, using two levels:

- **First level (FL):** a power-of-two size class — `floor(log2(size))`.
- **Second level (SL):** a linear subdivision of each FL class into `SL_INDEX_COUNT` (32) bins,
  taken from the next `log2(32) = 5` bits below the top set bit.

Each `(fl, sl)` pair has its own doubly-linked free list. Two bitmaps make the "find a bucket
that fits" step O(1):

- `FlBitmap` — bit `fl` set iff any SL bin under that FL is non-empty.
- `SlBitmap[fl]` — bit `sl` set iff free list `(fl, sl)` is non-empty.

To allocate, round the request up so the located bucket is guaranteed to hold blocks `>=` the
request, then a find-first-set over the bitmaps jumps straight to a non-empty bucket of adequate
size. This yields bounded-time, good-fit allocation with low fragmentation.

---

## 2. Data model

### Block header (CPU-side)

Every block — free or used — is described by an `FBlockHeader` (`GpuTlsfAllocator.h`). Headers
live in a CPU-side pool; **the GPU range itself stores no metadata**. Each header holds:

- `Offset`, `Size` — position within the managed GPU range (size is always a multiple of `MinBlockSize`).
- `PrevPhysIdx` / `NextPhysIdx` — the **physical chain**: all blocks in ascending offset order.
- `PrevFreeIdx` / `NextFreeIdx` — free-list linkage within a `(fl, sl)` bucket (unused while allocated).
- `Flags` — `FREE`, `PREV_FREE`, `PENDING_MOVE`, `SENTINEL`.
- Validation-only fields (`Magic`, `Crc`, `AllocSerial`, `DebugTag`) when `ENABLE_GPU_TLSF_VALIDATION` is on.

### Header pool (stable slots)

Headers are stored in a **chunked slot pool** (`HeaderChunks`, 4096 headers per chunk). Slots are
never relocated, and freed slots form an intrusive free list through `NextFreeIdx`. Because a
slot's address is stable for its lifetime, an `int32` slot index is a durable handle — this is
what `FGpuTlsfAllocation` wraps. Growing the pool appends a chunk; existing chunk pointers and
indices stay valid.

### Free-list grid

`FlBitmap` (uint32), `SlBitmap[FL_INDEX_COUNT]` (uint32 each), and `Blocks[FL_INDEX_COUNT * SL_INDEX_COUNT]`
(the per-bucket free-list heads).

### Key constants

| Constant | Value | Meaning |
|---|---|---|
| `SL_INDEX_COUNT` | 32 (`1 << 5`) | second-level bins per FL class (canonical) |
| `FL_INDEX_MAX` | 40 | largest size class the mapping math supports (`2^40` = 1 TiB) |
| `MinAlignmentLog2` | 4 by default, `[2,12]` | allocation granularity (`MinBlockSize = 1 << MinAlignmentLog2`) |
| `FL_INDEX_SHIFT` | `MinAlignmentLog2 + 5` | sizes below `1 << FL_INDEX_SHIFT` use the linear small-block region (FL=0) |

---

## 3. Size → bucket mapping

Implemented in `MappingInsert` / `MappingSearch`, matching the canonical formulation:

```
Small block (size < SmallBlockSize = 1 << FL_INDEX_SHIFT):
    fl = 0
    sl = size / (SmallBlockSize / SL_INDEX_COUNT)

Large block:
    fls = floor(log2(size))                          // top set bit
    sl  = (size >> (fls - 5)) ^ SL_INDEX_COUNT        // next 5 bits below it
    fl  = fls - (FL_INDEX_SHIFT - 1)                  // shift into a 0-based index (FL=0 reserved for small)
```

`MappingInsert` buckets a block by its exact size (used on free-list insert/remove).
`MappingSearch` first rounds the size **up** to the next sub-bin boundary, so the bucket it
selects only contains blocks large enough to satisfy the request (used on allocate).

`FindSuitableBlock` then masks `SlBitmap[fl]` from the requested `sl` upward; if that FL has no
adequate bin it climbs `FlBitmap` to the next non-empty FL and takes its lowest bin. Find-first /
find-last-set come from `FPlatformMath` intrinsics (`CountTrailingZeros`, `FloorLog2_64`).

**Good-fit fallback near a size-class boundary.** `MappingSearch`'s round-up (up to ~1/32 of the
request) can cross a power-of-two boundary into a higher first-level class than the one holding a
free block that is only marginally larger than the request. The clearest case is allocating close
to the full pool size: the round-up spills past the pool's own size class, so the bitmap search
skips the single block that actually fits and reports OOM. `Allocate` therefore has a fallback: if
the rounded search misses, it re-derives the request's **exact** (un-rounded) bucket, scans that
bucket's free list for a block genuinely `>=` the request, and otherwise climbs to the next
non-empty bucket above it (which fits by construction). This keeps the fast path O(1) while
guaranteeing that any request the pool can physically satisfy — including a near-pool-size single
allocation — succeeds.

---

## 4. Operation walkthroughs

### Allocate

1. Round the request up to `MinBlockSize`. If the caller asked for alignment stronger than the
   granularity, over-request by `Alignment - MinBlockSize` so a misaligned head can be trimmed.
2. `MappingSearch` + `FindSuitableBlock` locate a free block; `RemoveFreeBlock` pops it.
3. If extra alignment was requested, split at the aligned offset and return the head split to the
   free lists.
4. `FinishAllocation_Helper` tail-trims any excess (when the block is at least `request + MinBlockSize`),
   marks the block allocated, clears the successor's `PREV_FREE` hint, and updates stats.

### Free

1. Mark `FREE`, then **coalesce with physical neighbors** — forward (`CoalesceWithNext`) first so
   the surviving index stays valid, then backward (`CoalesceWithPrev`).
2. Maintain `FirstBlockIdx` if a forward coalesce changed the lowest block, then `InsertFreeBlock`
   the merged block into its bucket (LIFO push at the head).

### Resize (`Resize`)

- **Shrink:** split off the tail as free (coalescing it with a free successor); in place, no copy.
- **Grow into a free successor:** absorb part or all of the next physical block; in place, no copy.
- **Otherwise (relocate):** `Allocate` a fresh block, append one `FGpuTlsfCopyOp`, flag the source
  `PENDING_MOVE` and park it in `PendingSourceBlocks`. The source is released later by
  `CommitPendingMoves`. The in/out handle is updated to the new allocation in place.

### Defrag (`BuildDefragPlan` → caller copies → `CommitPendingMoves`)

`BuildDefragPlan` performs **left-compaction**: it walks live blocks in ascending offset order,
maintaining a write cursor that starts at the base, and slides each block down to the cursor,
packing all allocations against the low end and coalescing every hole into a single trailing free
region.

1. For each live block above the cursor, emit a copy op (source = current offset, destination =
   cursor), flag the block `PENDING_MOVE`, and record its target offset. Advance the cursor by the
   block's size. A block already at the cursor is left alone.
2. Because compaction only ever moves blocks *downward*, every op has `DstOffset < SrcOffset`, and
   source/destination ranges **may overlap** when the hole below a block is smaller than the block.
   The copy pass runs these as a **forward (ascending-address) copy**, which is safe precisely
   because `dst < src` (see deviation #6).
3. The move is applied **in place**: the block keeps its slot, so its `FGpuTlsfAllocation` handle is
   unchanged and only its `Offset` is rewritten — and not until `CommitPendingMoves` runs. Until
   then the recorded offsets still describe where the bytes live, so allocator state stays
   consistent with GPU memory. (Because the handle is stable, `OldAllocation == Allocation` for
   defrag ops; callers do **not** reconcile handles, unlike the resize-relocate case.)
4. `MaxOps` bounds the number of moves per call so defrag amortizes across frames. A partial plan is
   self-consistent: the packed prefix cannot overlap the untouched suffix, because the cursor never
   passes a block still sitting at its original offset.
5. After the caller schedules the GPU copies, `CommitPendingMoves` writes each block's target offset
   and rebuilds the physical chain, synthesizing a free block for every gap so all reclaimed space
   coalesces (a full pass leaves exactly one trailing free block).

This always makes forward progress; there is no configuration in which defrag stalls with free
space it cannot reclaim.

`ShouldDefragment` is an O(1) heuristic: it fires only when free space exceeds 16 MiB **and** the
largest free block is under half of total free bytes (i.e. the free pool is fractured).

---

## 5. Validation

When `ENABLE_GPU_TLSF_VALIDATION` is on (default outside Shipping/Test), each header carries a
`Magic` and a non-cryptographic XOR-fold `Crc` recomputed on every mutation, plus an `AllocSerial`
bumped on each allocate/free. `Free`/`GetOffset`/`GetSize` validate the handle and assert on
double-free and use-after-free; freed slots are poisoned. `CheckIntegrity` does a full sweep:
physical-chain continuity and contiguity, `PREV_FREE` consistency, bitmap ↔ free-list agreement,
correct bucket placement, and stat-counter cross-checks. All of this compiles out in Shipping/Test.

---

## 6. Deviations from canonical TLSF

The mapping, two-level bitmaps, good-fit search, splitting and coalescing are all faithful to the
paper. The departures below come from the GPU/engine context.

1. **Out-of-band metadata (no boundary tags).** Canonical TLSF embeds each block's header and a
   boundary tag inline at the start of the managed memory and reaches neighbors by pointer
   arithmetic into the heap. Here the managed range is GPU memory the CPU can't dereference, so
   **all** metadata lives in the separate CPU-side header pool and neighbors are referenced by slot
   index. The GPU bytes are never read or written by the allocator.

2. **Opaque, stable handles instead of raw pointers.** `Allocate` returns an `FGpuTlsfAllocation`
   (a header-slot index), not a payload pointer. Because slots never move, a handle survives pool
   growth and defrag relocation (relocation rewrites the slot's `Offset` in place). Callers read
   the current byte offset via `GetOffset`. The reference allocator returns a pointer that is
   invalidated by any move — which is why it has no move at all (see #5).

3. **No end-of-pool sentinel block.** The reference implementation terminates the heap with a
   zero-size "last" used block so coalescing never special-cases the boundary. This allocator seeds
   a single free block with `NextPhysIdx == INDEX_NONE` and tests for that explicitly instead. The
   `BLOCK_FLAG_SENTINEL` flag exists and is checked defensively (in `Walk`/`BuildDefragPlan`) but no
   block is ever instantiated with it.

4. **In-place pool growth (`Grow`) and a growable header pool.** Canonical TLSF is fixed over a
   static region; the reference impl's `tlsf_add_pool` adds *disjoint* pools. Here `Grow` extends
   the managed range **contiguously** by enlarging the trailing free block (or appending one),
   leaving every existing offset valid — the TLSF analog of bumping a high-water mark. The header
   slot pool itself also grows on demand in 4096-slot chunks.

5. **Relocation / compaction with caller-executed copies.** This is the largest functional
   addition. Canonical TLSF cannot move a live allocation (it would invalidate the pointer).
   `Resize` (relocate case) and `BuildDefragPlan` allocate a destination, **emit `FGpuTlsfCopyOp`s**
   describing GPU transfers, and hold the source in a `PENDING_MOVE` state until
   `CommitPendingMoves`. The allocator never touches GPU memory — the caller schedules the copies
   (e.g. via `GpuTlsfCopyPass`) and is responsible for **handle reconciliation**: rewrite any stored
   `OldAllocation` to the new `Allocation` before committing, or the next use trips a use-after-free
   assert.

6. **Defrag is left-compaction with in-place, possibly-overlapping moves.** Canonical TLSF has no
   compaction at all. `BuildDefragPlan` slides every live block down to a running write cursor
   (see §4), which guarantees forward progress from any fragmented state — unlike a scheme that
   moves a block only into a free hole at least as large below it, which stalls when every hole
   below a block is smaller than the block (e.g. geometric / mip-chain size classes). Two
   consequences distinguish it from a normal `Allocate`-driven move: (a) each op has
   `DstOffset < SrcOffset` and its ranges may overlap, so the copy pass must run a **forward**
   (ascending-address) copy — correct exactly because the destination is below the source; and
   (b) the relocation is applied to the block **in place** (its slot/handle is stable, only the
   offset changes on commit), so defrag callers never reconcile handles. The resize-relocate path,
   by contrast, still allocates a distinct non-overlapping destination and hands back a new handle.

7. **4 GiB cap per pool.** The size-class math supports up to `2^FL_INDEX_MAX` (1 TiB), but the
   companion copy shader addresses bytes with 32-bit offsets, so `Initialize`/`Grow` assert that the
   pool stays `<= UINT32_MAX`. Larger working sets are sharded across multiple allocators.

8. **Integrity/validation layer.** Per-header magic + CRC, ABA/use-after-free detection via
   `AllocSerial`, and the full `CheckIntegrity` walk are engineering additions not present in the
   paper, gated to compile out of shipping builds.

9. **Incremental statistics.** `UsedBytes`/`FreeBytes`/`LiveAllocations`/`FreeBlocks` and peaks are
   maintained incrementally; `LargestFreeBlock` is derived lazily from the bitmaps in `GetStats`
   rather than tracked per-op.

### Not deviations

The good-fit size mapping, the two-level bitmap search, LIFO insertion at the bucket head, the
small-block linear region for `FL=0`, and over-request-plus-head-trim alignment all follow the
reference design.

---

## 7. Threading

The allocator is **not internally synchronized** — callers serialize access, matching the RHI /
render-graph model. (The GPUScene adapter that consumes it inherits the same contract.)
