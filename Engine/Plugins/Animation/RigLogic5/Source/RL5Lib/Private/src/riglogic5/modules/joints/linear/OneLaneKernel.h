// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "riglogic5/TypeDefs.h"
#include "riglogic5/modules/joints/JointStorage.h"
#include "riglogic5/modules/joints/linear/BlockProcessors.h"
#include "riglogic5/modules/joints/linear/InterleavedBlock.h"
#include "riglogic5/modules/joints/linear/InterleavedBlockProcessors.h"
#include "riglogic5/system/simd/SIMD.h"
#include "riglogic5/utils/Macros.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace rl5 {

namespace linear {

// The pairs of the widest vector in the tallest block a set walks: the tallest height its kWalkedBeyondLaidHeights entry
// names over twice the widest vector's lanes (SSE: AVX's 16 rows, two pairs of its one vector, so a unit laid for AVX
// restores under SSE and sums each row in AVX's order); one where the entry names none.
template<typename TFVec, typename... TFRest>
struct WalkedBlockPairs
    : std::integral_constant<std::size_t,
                             (kWalkedBeyondLaidHeights[SetOfVec<TFVec>::value] == 0u)
                                 ? 1ul
                                 : (std::size_t{1} << rl5::impl::log2Of(kWalkedBeyondLaidHeights[SetOfVec<TFVec>::value])) /
                                       (2ul * TFVec::size())> {};

// A full block's 8x4 walk over every column of the group: each walk a pass down two of the vector's rows from `Row` on,
// handing the next pass its rows up to the block's height (PastLastPass).
template<typename TFVec, typename T, typename TProcessors, std::size_t Pairs>
struct DenseFullBlock {
    using Height = FullBlockStride<TFVec, Pairs>;
    using PastLastPass = std::integral_constant<std::size_t, Height::value>;
    const std::uint16_t* inputIndices;
    const std::uint16_t* inputIndicesEndAlignedTo4;
    const std::uint16_t* inputIndicesEndAlignedTo8;
    const std::uint16_t* inputIndicesEnd;
    const float* inputs;

    template<std::size_t Row>
    FORCE_INLINE void operator()(const T* values, float* outbuf, std::integral_constant<std::size_t, Row> /*unused*/) const {
        TProcessors::blocks8x4(inputIndices,
                               inputIndicesEndAlignedTo4,
                               inputIndicesEnd,
                               inputs,
                               values + Row,
                               Height{},
                               outbuf + Row);
        (*this)(values, outbuf, std::integral_constant<std::size_t, Row + 2ul * TFVec::size()>{});
    }

    FORCE_INLINE void operator()(const T* /*unused*/, float* /*unused*/, PastLastPass /*unused*/) const {
    }

    // The interleaved block, its half block summed in the full block's order, its rows from outbuf's block height on.
    template<std::size_t Row>
    FORCE_INLINE void interleaved(const T* values,
                                  std::size_t halfStride,
                                  float* outbuf,
                                  std::true_type rides,
                                  std::integral_constant<std::size_t, Row> row) const {
        const InterleavedBlock<T, Height> block{values, {}, halfStride, numColumns()};
        HalfBlockBehind<TFVec, T, Height, Row / 2ul> half{block};
        processInterleavedBlocks8x4<TFVec>(inputIndices,
                                           inputIndicesEndAlignedTo4,
                                           inputIndicesEnd,
                                           inputs,
                                           block,
                                           row,
                                           half,
                                           outbuf + Row);
        interleaved(values, halfStride, outbuf, rides, std::integral_constant<std::size_t, Row + 2ul * TFVec::size()>{});
    }

    FORCE_INLINE void interleaved(const T* /*unused*/,
                                  std::size_t /*unused*/,
                                  float* /*unused*/,
                                  std::true_type /*unused*/,
                                  PastLastPass /*unused*/) const {
    }

    // The interleaved block, its half block summed in the 4x8 order: one pass, a set that does not ride walking the
    // heights it lays.
    FORCE_INLINE void interleaved(const T* values,
                                  std::size_t halfStride,
                                  float* outbuf,
                                  std::false_type /*unused*/,
                                  std::integral_constant<std::size_t, 0ul> row) const {
        static_assert(Pairs == 1ul, "a block of more than one pass rides its half block");
        const InterleavedBlock<T, Height> block{values, {}, halfStride, numColumns()};
        NoHalfBlock<TFVec, T> none;
        processInterleavedBlocks8x4<TFVec>(inputIndices,
                                           inputIndicesEndAlignedTo4,
                                           inputIndicesEnd,
                                           inputs,
                                           block,
                                           row,
                                           none,
                                           outbuf);
        processInterleavedHalfBlock4x8<TFVec>(inputIndices,
                                              inputIndicesEndAlignedTo8,
                                              inputIndicesEnd,
                                              inputs,
                                              block,
                                              outbuf + 2ul * TFVec::size());
    }

    // The last block over more than half the block height, its columns `stride` apart.
    template<std::size_t Row>
    FORCE_INLINE void lastBlock(const T* values,
                                std::size_t stride,
                                float* outbuf,
                                std::integral_constant<std::size_t, Row> /*unused*/) const {
        BlockProcessors<TFVec, T>::blocks8x4(inputIndices,
                                             inputIndicesEndAlignedTo4,
                                             inputIndicesEnd,
                                             inputs,
                                             values + Row,
                                             stride,
                                             outbuf + Row);
        lastBlock(values, stride, outbuf, std::integral_constant<std::size_t, Row + 2ul * TFVec::size()>{});
    }

    FORCE_INLINE void lastBlock(const T* /*unused*/, std::size_t /*unused*/, float* /*unused*/, PastLastPass /*unused*/) const {
    }

    // A half block with no full block ahead of it, its columns `stride` apart: a pass down one vector of its rows.
    template<std::size_t Row>
    FORCE_INLINE void halfBlock(const T* values,
                                std::size_t stride,
                                float* outbuf,
                                std::integral_constant<std::size_t, Row> /*unused*/) const {
        BlockProcessors<TFVec, T>::blocks4x8(inputIndices,
                                             inputIndicesEndAlignedTo8,
                                             inputIndicesEnd,
                                             inputs,
                                             values + Row,
                                             stride,
                                             outbuf + Row);
        halfBlock(values, stride, outbuf, std::integral_constant<std::size_t, Row + TFVec::size()>{});
    }

    FORCE_INLINE void halfBlock(const T* /*unused*/,
                                std::size_t /*unused*/,
                                float* /*unused*/,
                                std::integral_constant<std::size_t, Height::value / 2ul> /*unused*/) const {
    }

    FORCE_INLINE std::uint32_t numColumns() const {
        return static_cast<std::uint32_t>(inputIndicesEnd - inputIndices);
    }
};

// The group's last full block and the half block laid behind its columns, walked by `walk` in the order of the set's
// walks (`rides`: the full block's 8x4 order, else the 4x8 one), the rows of both written.
template<typename TFVec, std::size_t Pairs, typename T, typename TWalk, bool Rides>
static FORCE_INLINE void rideHalfBlock(std::integral_constant<bool, Rides> rides,
                                       const TWalk& walk,
                                       const T* values,
                                       std::size_t lastBlockStride,
                                       const std::uint16_t* outputIndices,
                                       float* outputs) {
    alignas(TFVec::alignment()) float outbuf[3ul * Pairs * TFVec::size()];
    walk.interleaved(values, lastBlockStride, static_cast<float*>(outbuf), rides, std::integral_constant<std::size_t, 0ul>{});
    // The full block's rows to the block height, a constant, as its walk alone writes them, then the half block's.
    constexpr std::size_t fullBlockHeight = FullBlockStride<TFVec, Pairs>::value;
    for (std::size_t i = 0ul; i < fullBlockHeight; ++i) {
        outputs[outputIndices[i]] = outbuf[i];
    }
    for (std::size_t i = fullBlockHeight; i < fullBlockHeight + lastBlockStride; ++i) {
        outputs[outputIndices[i]] = outbuf[i];
    }
}

/*
 * Orchestrate the execution of the needed block processors for a given joint group
 *
 * The group's values lie block after block, each block column-major: block b holds its blockHeight
 * rows of every column, column c's rows contiguous; a half block behind the last full block lies behind each four of
 * that block's columns (layOutBlocks). Under the 8-lane vector a group of 19 rows x 5 columns at block
 * height 16 (`region`: columns 5 / 4 / 0, rows 19 / 16 / 16) is one full block and a half block of 3 rows, laid as
 * one interleaved block (the full rows walk at their height, the half rows at theirs, a run-time stride):
 *
 *   values  chunk 0 (cols 0-3)  col 0: r0 .. r15 | ... | col 3: r0 .. r15 | col 0: r16 r17 r18 | ... | col 3: r16 r17 r18
 *           chunk 1 (col 4)     col 4: r0 .. r15 | col 4: r16 r17 r18                                     95 floats
 *
 *   one iteration over chunk 0, then column 4 as the 8x1 remainder
 *     in_c    = broadcast(inputs[columnIndices[c]])                 the column's control
 *     sum1   += (r0 .. r7 of c) * in_c                              two vectors per column,
 *     sum2   += (r8 .. r15 of c) * in_c                             the 8x4 iteration's into sum1 .. sum8
 *     half   += (8 weights from column c's r16) * in_c              into the half block's four, one unaligned vector
 *                                                                   whose last five lanes are the next columns' (past
 *                                                                   column 4: the next group's or the storage's slack)
 *     outbuf[0 .. 18] -> outputs[rowIndices[0 .. 18]]              lanes 19-23 are past the column, dropped
 *
 * That is the walk of a set whose walks sum a half block behind a full block in the block's order (`Rides`); under one
 * that does not, the half rows walk in the 4x8 order after the full rows. A last block over half the block height
 * walks blocks8x4 at its column stride, its lanes past its rows dropped; a half block with no full block ahead of it,
 * blocks4x8.
 */
template<typename TFVec, typename T, bool Prefetch, bool Rides, std::size_t Pairs = 1ul>
static FORCE_INLINE void processJointGroupBlocks(const GroupView& jointGroup,
                                                 const std::uint16_t* columnIndices,
                                                 const std::uint16_t* rowIndices,
                                                 const float* inputs,
                                                 float* outputs) {
    // The prefetch distance is tuned to one pass down a block.
    using Processors = typename std::conditional<(Prefetch && (Pairs == 1ul) && (WeightsPrefetchBytes<TFVec, T>::value != 0ul)),
                                                 PrefetchingBlockProcessors<TFVec, T>,
                                                 BlockProcessors<TFVec, T>>::type;
    const T* values = static_cast<const T*>(jointGroup.values);
    const Region& region = jointGroup.region;
    const std::uint16_t* const inputIndices = columnIndices;
    const std::uint16_t* const inputIndicesEnd = inputIndices + region.columns.size;
    const std::uint16_t* const inputIndicesEndAlignedTo4 = inputIndices + region.columns.sizeAlignedTo4;
    const std::uint16_t* const inputIndicesEndAlignedTo8 = inputIndices + region.columns.sizeAlignedTo8;
    const std::uint16_t* outputIndices = rowIndices;
    const std::uint16_t* const outputIndicesEnd = outputIndices + region.rows.size;
    const std::uint16_t* const outputIndicesEndPaddedToLastFullBlock = outputIndices + region.rows.sizePaddedToLastFullBlock;
    const std::uint16_t* const outputIndicesEndPaddedToSecondLastFullBlock =
        outputIndices + region.rows.sizePaddedToSecondLastFullBlock;
    constexpr std::size_t fullBlockHeight = FullBlockStride<TFVec, Pairs>::value;
    constexpr std::size_t halfBlockHeight = fullBlockHeight / 2ul;
    const std::size_t fullBlockSize = jointGroup.region.columns.size * fullBlockHeight;
    const std::size_t lastBlockStride = lastBlockStrideOf(region.rows.size, fullBlockHeight, kLinearPadTo);
    const bool halfBlockBehind = laysInterleavedBlock(region);
    const std::uint16_t* const outputIndicesEndOfTwoVectorBlocks =
        halfBlockBehind ? (outputIndicesEndPaddedToSecondLastFullBlock - fullBlockHeight)
                        : outputIndicesEndPaddedToSecondLastFullBlock;
    const DenseFullBlock<TFVec, T, Processors, Pairs> walk{inputIndices,
                                                           inputIndicesEndAlignedTo4,
                                                           inputIndicesEndAlignedTo8,
                                                           inputIndicesEnd,
                                                           inputs};
    // Process portion of matrix that's partitionable into 8x4 blocks
    for (; outputIndices < outputIndicesEndOfTwoVectorBlocks; outputIndices += fullBlockHeight, values += fullBlockSize) {
        alignas(TFVec::alignment()) float outbuf[fullBlockHeight];
        walk(values, static_cast<float*>(outbuf), std::integral_constant<std::size_t, 0ul>{});
        for (std::size_t i = 0ul; i < fullBlockHeight; ++i) {
            outputs[outputIndices[i]] = outbuf[i];
        }
    }
    if (halfBlockBehind) {
        rideHalfBlock<TFVec, Pairs>(std::integral_constant<bool, Rides>{}, walk, values, lastBlockStride, outputIndices, outputs);
    } else if (outputIndices < outputIndicesEndPaddedToLastFullBlock) {
        // The last block over more than half the block height: its lanes past its rows, read past its columns, dropped
        alignas(TFVec::alignment()) float outbuf[fullBlockHeight];
        walk.lastBlock(values, lastBlockStride, static_cast<float*>(outbuf), std::integral_constant<std::size_t, 0ul>{});
        for (std::size_t i = 0ul; i < (region.rows.size % fullBlockHeight); ++i) {
            outputs[outputIndices[i]] = outbuf[i];
        }
    } else if (outputIndices < outputIndicesEnd) {
        // Process vertical remainder portion of matrix that's partitionable into 4x8 blocks
        alignas(TFVec::alignment()) float outbuf[halfBlockHeight];
        walk.halfBlock(values, lastBlockStride, static_cast<float*>(outbuf), std::integral_constant<std::size_t, 0ul>{});
        // The lanes past the rows, read past the block's columns, dropped
        auto maskOffStart = static_cast<std::size_t>(outputIndicesEnd - outputIndices);
        for (std::size_t i = 0; i < maskOffStart; ++i) {
            outputs[outputIndices[i]] = outbuf[i];
        }
    }
}

// The block walk at the group's block height over the instruction set's vectors, widest first; a height none of
// them has walks with the narrowest.
template<typename T, bool Prefetch, bool Rides, typename TFVec>
static FORCE_INLINE void walkBlocks(const GroupView& jointGroup,
                                    const std::uint16_t* columnIndices,
                                    const std::uint16_t* rowIndices,
                                    const float* inputs,
                                    float* outputs) {
    processJointGroupBlocks<TFVec, T, Prefetch, Rides>(jointGroup, columnIndices, rowIndices, inputs, outputs);
}

template<typename T, bool Prefetch, bool Rides, typename TFVec, typename TFNext, typename... TFRest>
static FORCE_INLINE void walkBlocks(const GroupView& jointGroup,
                                    const std::uint16_t* columnIndices,
                                    const std::uint16_t* rowIndices,
                                    const float* inputs,
                                    float* outputs) {
    if (jointGroup.blockHeight == 2u * static_cast<std::uint32_t>(TFVec::size())) {
        processJointGroupBlocks<TFVec, T, Prefetch, Rides>(jointGroup, columnIndices, rowIndices, inputs, outputs);
    } else {
        walkBlocks<T, Prefetch, Rides, TFNext, TFRest...>(jointGroup, columnIndices, rowIndices, inputs, outputs);
    }
}

// A block taller than the set lays, in a pass a pair of its vector's rows: out of line, one body for every rotation and
// read form of the set's walks (the prefetch distance is tuned to one pass down a block, so none is taken).
template<typename TFVec, typename T, bool Rides>
static RL5_NOINLINE void processTallerJointGroupBlocks(const GroupView& jointGroup,
                                                       const std::uint16_t* columnIndices,
                                                       const std::uint16_t* rowIndices,
                                                       const float* inputs,
                                                       float* outputs) {
    processJointGroupBlocks<TFVec, T, false, Rides, WalkedBlockPairs<TFVec>::value>(jointGroup,
                                                                                    columnIndices,
                                                                                    rowIndices,
                                                                                    inputs,
                                                                                    outputs);
}

// The block walk at every height the set walks: the heights it lays (walkBlocks), and ahead of them, where the tallest
// walked block holds more than one pair of the widest vector, that height in as many passes.
template<typename T, bool Prefetch, bool Rides, typename... TFVecs>
static FORCE_INLINE void walkSetHeights(std::false_type /*unused*/,
                                        const GroupView& jointGroup,
                                        const std::uint16_t* columnIndices,
                                        const std::uint16_t* rowIndices,
                                        const float* inputs,
                                        float* outputs) {
    walkBlocks<T, Prefetch, Rides, TFVecs...>(jointGroup, columnIndices, rowIndices, inputs, outputs);
}

template<typename T, bool Prefetch, bool Rides, typename TFVec, typename... TFRest>
static FORCE_INLINE void walkSetHeights(std::true_type /*unused*/,
                                        const GroupView& jointGroup,
                                        const std::uint16_t* columnIndices,
                                        const std::uint16_t* rowIndices,
                                        const float* inputs,
                                        float* outputs) {
    constexpr std::size_t pairs = WalkedBlockPairs<TFVec, TFRest...>::value;
    if (jointGroup.blockHeight == static_cast<std::uint32_t>(FullBlockStride<TFVec, pairs>::value)) {
        processTallerJointGroupBlocks<TFVec, T, Rides>(jointGroup, columnIndices, rowIndices, inputs, outputs);
    } else {
        walkBlocks<T, Prefetch, Rides, TFVec, TFRest...>(jointGroup, columnIndices, rowIndices, inputs, outputs);
    }
}

// One lane's delta-matrix product over a Linear group: `inputs[columnIndices[c]]` times the group's
// values into `outputs[rowIndices[r]]`, then the rotation adapter over the outputs in the pair's layout (`Dense`).
template<typename T, class TRotation, bool Prefetch, bool Rides, bool Dense, typename... TFVecs>
void evaluateOneLane(const GroupView& jointGroup,
                     const std::uint16_t* columnIndices,
                     const std::uint16_t* rowIndices,
                     const JointConversion& conversion,
                     const float* inputs,
                     float* outputs) {
    walkSetHeights<T, Prefetch, Rides, TFVecs...>(std::integral_constant<bool, (WalkedBlockPairs<TFVecs...>::value > 1ul)>{},
                                                  jointGroup,
                                                  columnIndices,
                                                  rowIndices,
                                                  inputs,
                                                  outputs);
    TRotation::template convert<Dense>(jointGroup, rowIndices, conversion, outputs);
}

}  // namespace linear

}  // namespace rl5
