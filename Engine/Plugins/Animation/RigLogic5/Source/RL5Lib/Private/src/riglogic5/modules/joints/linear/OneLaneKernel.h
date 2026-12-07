// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic5/TypeDefs.h"
#include "riglogic5/modules/joints/JointStorage.h"
#include "riglogic5/modules/joints/linear/LaneTileKernel.h"
#include "riglogic5/system/simd/InstructionSets.h"
#include "riglogic5/system/simd/SIMD.h"
#include "riglogic5/utils/Macros.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace rl5 {

namespace linear {

// A block's column stride: a full block's, its height, a constant every column starts on a vector at; a last block's,
// its rows, a run-time value its columns start between vectors at.
template<typename TFVec>
using FullBlockStride = std::integral_constant<std::size_t, 2ul * TFVec::size()>;

template<typename TFVec, typename T, std::size_t Stride>
static FORCE_INLINE TFVec loadWeights(const T* values, std::integral_constant<std::size_t, Stride> /*unused*/) {
    static_assert((Stride % TFVec::size()) == 0ul, "a constant stride keeps every column on a vector");
    return TFVec::fromAlignedSource(values);
}

template<typename TFVec, typename T>
static FORCE_INLINE TFVec loadWeights(const T* values, std::size_t /*unused*/) {
    return TFVec::fromUnalignedSource(values);
}

/*
 * Process the remainder portion after 8x4 blocks
 *
 * Consumes 4 x 2 values per input index, but input indexes are processed one
 * by one. The maximum number of iterations performed is 3, as anything larger
 * would be already consumed by the 8x4 block processor. It's executed only
 * after the 8x4 block processor in cases when the matrix column count is not
 * divisible by 8.
 *
 *  [ x x x x x x x x X Y Z ] Input Vector
 *
 *    0 1 2 3 4 5 6 7 8 9 0
 *  0 x x x x x x x x A C E  |  X * A + Y * C + Z * E
 *  1 x x x x x x x x A C E  |  X * A + Y * C + Z * E
 *  2 x x x x x x x x A C E  |  X * A + Y * C + Z * E
 *  3 x x x x x x x x A C E  |  X * A + Y * C + Z * E
 *  4 x x x x x x x x B D F  |  X * B + Y * D + Z * F
 *  5 x x x x x x x x B D F  |  X * B + Y * D + Z * F
 *  6 x x x x x x x x B D F  |  X * B + Y * D + Z * F
 *  7 x x x x x x x x B D F  |  X * B + Y * D + Z * F
 *  8 x x x x x x x x x x x  |
 *  9 x x x x x x x x x x x  |
 * 10 x x x x x x x x x x x  |
 * 11 x x x x x x x x x x x  |
 *
 */
template<typename TFVec, typename T, typename TStride>
static FORCE_INLINE void processBlocks8x1(const std::uint16_t* inputIndicesEndAlignedTo4,
                                          const std::uint16_t* inputIndicesEnd,
                                          const float* inputs,
                                          const T* values,
                                          TStride columnStride,
                                          TFVec& sum1,
                                          TFVec& sum2) {
    const std::size_t stride = columnStride;
    for (const std::uint16_t* inputIndices = inputIndicesEndAlignedTo4; inputIndices < inputIndicesEnd;
         ++inputIndices, values += stride) {
        const TFVec inputVec{inputs[*inputIndices]};
        const TFVec blk1 = loadWeights<TFVec>(values, columnStride);
        const TFVec blk2 = loadWeights<TFVec>(values + TFVec::size(), columnStride);
        accumulate(sum1, blk1, inputVec);
        accumulate(sum2, blk2, inputVec);
    }
}

// A full block's listed 8x4 walk with no third vector.
template<typename TFVec, typename T>
struct NoHalfBlock {
    template<std::uint32_t Residue>
    FORCE_INLINE void accumulateListed(std::uint32_t /*unused*/, const TFVec& /*unused*/) {
    }

    FORCE_INLINE void store(float* /*unused*/) {
    }
};

// The half block a group's last full block stands ahead of, summed in that block's 8x4 order, where a half block alone
// sums in the 4x8 one: a column lands in the accumulator of its residue of four up to the 4-aligned end and in the first
// past it, the reduction is the block's. `values` is its next column's rows, `stride` (its rows) apart, its lanes past
// the rows read past the column and dropped. The dense walk walks it alone behind its block (accumulate4, accumulate1),
// so its reads stay one ascending stream through the group's values into the next group's, the stream the processor's
// prefetcher follows; the listed walk, whose reads are no stream, walks it as its block's third vector (accumulateListed).
template<typename TFVec, typename T>
struct HalfBlockBehind {
    const T* values;
    std::size_t stride;
    TFVec sum1;
    TFVec sum2;
    TFVec sum3;
    TFVec sum4;

    HalfBlockBehind(const T* first, std::size_t columnStride) :
        values{first},
        stride{columnStride},
        sum1{},
        sum2{},
        sum3{},
        sum4{} {
    }

    FORCE_INLINE void accumulate4(const TFVec& inputVec1,
                                  const TFVec& inputVec2,
                                  const TFVec& inputVec3,
                                  const TFVec& inputVec4) {
        sum1 += (loadWeights<TFVec>(values, stride) * inputVec1);
        sum2 += (loadWeights<TFVec>(values + stride, stride) * inputVec2);
        sum3 += (loadWeights<TFVec>(values + stride * 2ul, stride) * inputVec3);
        sum4 += (loadWeights<TFVec>(values + stride * 3ul, stride) * inputVec4);
        values += 4ul * stride;
    }

    FORCE_INLINE void accumulate1(const TFVec& inputVec) {
        accumulate(sum1, loadWeights<TFVec>(values, stride), inputVec);
        values += stride;
    }

    // The listed walk's column `column` of residue `Residue`, read from the first column on.
    template<std::uint32_t Residue>
    FORCE_INLINE void accumulateListed(std::uint32_t column, const TFVec& inputVec) {
        TFVec& sum = (Residue == 0u) ? sum1 : ((Residue == 1u) ? sum2 : ((Residue == 2u) ? sum3 : sum4));
        accumulate(sum, loadWeights<TFVec>(values + static_cast<std::size_t>(column) * stride, stride), inputVec);
    }

    FORCE_INLINE void store(float* outbuf) {
        sum1 += sum2;
        sum3 += sum4;
        sum1 += sum3;
        sum1.alignedStore(outbuf);
    }
};

// Whether a group's last block is a half block with a full block ahead of it, walked as HalfBlockBehind, under a set
// whose walks sum it in that block's order (std::true_type); a set's walks that do not never ask. The full blocks end short of
// the rows only there: a last block over half the block height is masked off, its full blocks ending past the rows
// (regionOf).
static FORCE_INLINE bool halfBlockBehindAFullBlock(const Region& region, std::true_type /*unused*/) {
    return (region.rows.sizePaddedToLastFullBlock != 0u) && (region.rows.sizePaddedToLastFullBlock < region.rows.size);
}

static FORCE_INLINE bool halfBlockBehindAFullBlock(const Region& /*unused*/, std::false_type /*unused*/) {
    return false;
}

// Four columns of an 8x4 block into the eight accumulators, processBlocks8x4's loop body, which stays as
// written; the prefetching form reads this. Each weight vector is loaded, multiplied and added in turn: eight loads ahead of the
// multiplies made gcc 13 spill four accumulators in the half-float loop (40 instructions and 8 stack operands per 32 weights
// against 36 and none; Zen 4, a face rig at LOD 0, one lane, half 0.0468 -> 0.0357 ms), clang and MSVC emit the same loop either
// way.
template<typename TFVec, typename T, typename TStride>
static FORCE_INLINE void accumulate8x4(const std::uint16_t* inputIndices,
                                       const float* inputs,
                                       const T* values,
                                       TStride columnStride,
                                       TFVec& sum1,
                                       TFVec& sum2,
                                       TFVec& sum3,
                                       TFVec& sum4,
                                       TFVec& sum5,
                                       TFVec& sum6,
                                       TFVec& sum7,
                                       TFVec& sum8) {
    const TFVec inputVec1{inputs[inputIndices[0]]};
    const TFVec inputVec2{inputs[inputIndices[1]]};
    const TFVec inputVec3{inputs[inputIndices[2]]};
    const TFVec inputVec4{inputs[inputIndices[3]]};
    const std::size_t stride = columnStride;
    sum1 += (loadWeights<TFVec>(values, columnStride) * inputVec1);
    sum2 += (loadWeights<TFVec>(values + TFVec::size(), columnStride) * inputVec1);
    sum3 += (loadWeights<TFVec>(values + stride, columnStride) * inputVec2);
    sum4 += (loadWeights<TFVec>(values + stride + TFVec::size(), columnStride) * inputVec2);
    sum5 += (loadWeights<TFVec>(values + stride * 2ul, columnStride) * inputVec3);
    sum6 += (loadWeights<TFVec>(values + stride * 2ul + TFVec::size(), columnStride) * inputVec3);
    sum7 += (loadWeights<TFVec>(values + stride * 3ul, columnStride) * inputVec4);
    sum8 += (loadWeights<TFVec>(values + stride * 3ul + TFVec::size(), columnStride) * inputVec4);
}

/*
 * Process the main portion of the matrix that's partitionable into 8x4 blocks
 *
 * Consumes 4 x 2 values per input index, and loads 4 input indexes per iteration,
 * thus a single iteration processes 32 values. This is the most performant of all
 * the block processors as for every 4 x 2 values only a single input vector needs
 * to be filled (which is expensive as it involves a lot of shuffle instructions).
 *
 *  [ S T U V W X Y Z x x x ] Input Vector
 *
 *    0 1 2 3 4 5 6 7 8 9 0
 *  0 A C E G I K M O x x x  |  S * A + T * C + U * E + V * G + W * I + X * K + Y * M + Z * O
 *  1 A C E G I K M O x x x  |  S * A + T * C + U * E + V * G + W * I + X * K + Y * M + Z * O
 *  2 A C E G I K M O x x x  |  S * A + T * C + U * E + V * G + W * I + X * K + Y * M + Z * O
 *  3 A C E G I K M O x x x  |  S * A + T * C + U * E + V * G + W * I + X * K + Y * M + Z * O
 *  4 B D F H J L N P x x x  |  S * B + T * D + U * F + V * H + W * J + X * L + Y * N + Z * P
 *  5 B D F H J L N P x x x  |  S * B + T * D + U * F + V * H + W * J + X * L + Y * N + Z * P
 *  6 B D F H J L N P x x x  |  S * B + T * D + U * F + V * H + W * J + X * L + Y * N + Z * P
 *  7 B D F H J L N P x x x  |  S * B + T * D + U * F + V * H + W * J + X * L + Y * N + Z * P
 *  8 x x x x x x x x x x x  |
 *  9 x x x x x x x x x x x  |
 * 10 x x x x x x x x x x x  |
 * 11 x x x x x x x x x x x  |
 *
 */
template<typename TFVec, typename T, typename TStride>
static FORCE_INLINE void processBlocks8x4(const std::uint16_t* inputIndicesStart,
                                          const std::uint16_t* inputIndicesEndAlignedTo4,
                                          const std::uint16_t* inputIndicesEnd,
                                          const float* inputs,
                                          const T* values,
                                          TStride columnStride,
                                          float* outbuf) {
    TFVec sum1{};
    TFVec sum2{};
    TFVec sum3{};
    TFVec sum4{};
    TFVec sum5{};
    TFVec sum6{};
    TFVec sum7{};
    TFVec sum8{};
    for (const std::uint16_t* inputIndices = inputIndicesStart; inputIndices < inputIndicesEndAlignedTo4;
         inputIndices += 4ul, values += (4ul * columnStride)) {
        accumulate8x4(inputIndices, inputs, values, columnStride, sum1, sum2, sum3, sum4, sum5, sum6, sum7, sum8);
    }
    // Process 8x1 horizontal remainder portion after 8x4 blocks are consumed
    processBlocks8x1(inputIndicesEndAlignedTo4, inputIndicesEnd, inputs, values, columnStride, sum1, sum2);

    sum1 += sum3;
    sum2 += sum4;
    sum5 += sum7;
    sum6 += sum8;
    sum1 += sum5;
    sum2 += sum6;

    sum1.alignedStore(outbuf);
    sum2.alignedStore(outbuf + TFVec::size());
}

// Bytes ahead of its loads at which the 8x4 block processor prefetches the weights, the two cache lines at that
// distance, 0 running the processor as written. Float weights, in a build with RL5_BUILD_WITH_PREFETCH: 128
// under the SSE and AVX vectors and 512 under NEON's; in one without, 0. Measured: Zen 4 (Threadripper PRO 7985WX), a
// large face rig's dense one-lane evaluate, pinned and interleaved, the median of 11 rounds with its quartiles, 128
// against 0: hot, the weights in cache, AVX 85.1 against 84.0 us, paired 1.001 [0.970 .. 1.256], SSE 122.3 against 118.7
// us, paired 0.975 [0.941 .. 1.013]; cold, 48 rigs evaluated in turn, 104 MB against a 32 MB last-level cache, AVX 349
// against 358 us, paired 1.008 [0.968 .. 1.112], SSE 349 against 360 us, paired 0.993 [0.849 .. 1.213]; one line an
// iteration in place of two: no better; 28 and 66 thousand more instructions a frame of that rig under AVX and SSE.
// Cortex-A57, 512: 7.3-7.7 percent faster at LOD 0 idle, within 1 percent under three streaming readers; 256 halves the
// gain in the harness. Half-float weights: 0 under the x86 vectors (Zen 4: 64, 128 and 256 bytes 0.9-5.9 percent slower
// on two face rigs, within 2 percent on a third face rig and an ML rig) and 0 under NEON's (unmeasured: the Cortex-A57
// resolves half-float storage to float). The synthesized widths and the AVX-512 vector: unmeasured, 0.
template<typename TFVec, typename T>
struct WeightsPrefetchBytes : std::integral_constant<std::size_t, 0ul> {};

#ifdef RL5_BUILD_WITH_PREFETCH
    #if defined(RL5_BUILD_WITH_SSE) || defined(RL5_BUILD_WITH_AVX) || defined(RL5_BUILD_WITH_AVX512)
template<trimd::FPModel TM, typename TMeta>
struct WeightsPrefetchBytes<trimd::sse::TF128<TM, 4, TMeta>, float> : std::integral_constant<std::size_t, 128ul> {};
    #endif  // RL5_BUILD_WITH_SSE || RL5_BUILD_WITH_AVX || RL5_BUILD_WITH_AVX512

    #if defined(RL5_BUILD_WITH_AVX) || defined(RL5_BUILD_WITH_AVX512)
template<trimd::FPModel TM, typename TMeta>
struct WeightsPrefetchBytes<trimd::avx::TF256<TM, TMeta>, float> : std::integral_constant<std::size_t, 128ul> {};
    #endif  // RL5_BUILD_WITH_AVX || RL5_BUILD_WITH_AVX512

    #ifdef RL5_BUILD_WITH_NEON
template<trimd::FPModel TM, typename TMeta>
struct WeightsPrefetchBytes<trimd::neon::TF128<TM, 4, TMeta>, float> : std::integral_constant<std::size_t, 512ul> {};
    #endif  // RL5_BUILD_WITH_NEON
#endif      // RL5_BUILD_WITH_PREFETCH

// Whether any of a set's widths prefetches its T weights. The one-lane walks are instantiated by it, not by
// `Configuration::cpu.prefetch` alone: where no width prefetches (half floats on x86) both settings run one walk.
template<typename T, typename... TFVecs>
struct PrefetchesAny : std::false_type {};

template<typename T, typename TFVec, typename... TFRest>
struct PrefetchesAny<T, TFVec, TFRest...>
    : std::integral_constant<bool, (WeightsPrefetchBytes<TFVec, T>::value != 0ul) || PrefetchesAny<T, TFRest...>::value> {};

// The iterations of an 8x4 walk over `columns` x 2 vectors of T, from its start, whose farther prefetched
// line, Distance + cacheLineAlignment bytes in, starts inside the walk.
template<typename TFVec, typename T, std::size_t Distance>
static FORCE_INLINE std::size_t prefetchedIterations(std::size_t columns) {
    constexpr std::size_t iterationBytes = 8ul * TFVec::size() * sizeof(T);
    constexpr std::size_t reach = Distance + cacheLineAlignment;
    const std::size_t walkBytes = columns * 2ul * TFVec::size() * sizeof(T);
    return (walkBytes > reach) ? (((walkBytes - reach - 1ul) / iterationBytes) + 1ul) : 0ul;
}

// processBlocks8x4 with the weights prefetched `Distance` bytes ahead over the first prefetchedIterations,
// plain after: the address is formed in integer space and never leaves the block's columns, and no
// iteration compares anything.
template<typename TFVec, typename T, std::size_t Distance>
static FORCE_INLINE void processBlocks8x4Prefetching(const std::uint16_t* inputIndicesStart,
                                                     const std::uint16_t* inputIndicesEndAlignedTo4,
                                                     const std::uint16_t* inputIndicesEnd,
                                                     const float* inputs,
                                                     const T* values,
                                                     float* outbuf) {
    TFVec sum1{};
    TFVec sum2{};
    TFVec sum3{};
    TFVec sum4{};
    TFVec sum5{};
    TFVec sum6{};
    TFVec sum7{};
    TFVec sum8{};
    const std::size_t iterations = static_cast<std::size_t>(inputIndicesEndAlignedTo4 - inputIndicesStart) / 4ul;
    const std::size_t prefetched =
        prefetchedIterations<TFVec, T, Distance>(static_cast<std::size_t>(inputIndicesEnd - inputIndicesStart));
    const std::uint16_t* const prefetchedEnd = inputIndicesStart + 4ul * std::min(prefetched, iterations);
    const std::uint16_t* inputIndices = inputIndicesStart;
    for (; inputIndices < prefetchedEnd; inputIndices += 4ul, values += (8ul * TFVec::size())) {
        const std::uintptr_t ahead = reinterpret_cast<std::uintptr_t>(values) + Distance;
        TFVec::prefetchT0(reinterpret_cast<const T*>(ahead));
        TFVec::prefetchT0(reinterpret_cast<const T*>(ahead + cacheLineAlignment));
        accumulate8x4(inputIndices, inputs, values, FullBlockStride<TFVec>{}, sum1, sum2, sum3, sum4, sum5, sum6, sum7, sum8);
    }
    for (; inputIndices < inputIndicesEndAlignedTo4; inputIndices += 4ul, values += (8ul * TFVec::size())) {
        accumulate8x4(inputIndices, inputs, values, FullBlockStride<TFVec>{}, sum1, sum2, sum3, sum4, sum5, sum6, sum7, sum8);
    }
    processBlocks8x1(inputIndicesEndAlignedTo4, inputIndicesEnd, inputs, values, FullBlockStride<TFVec>{}, sum1, sum2);
    sum1 += sum3;
    sum2 += sum4;
    sum5 += sum7;
    sum6 += sum8;
    sum1 += sum5;
    sum2 += sum6;
    sum1.alignedStore(outbuf);
    sum2.alignedStore(outbuf + TFVec::size());
}

/*
 * Process the remainder portion after 4x8 blocks
 *
 * Consumes 4 x 1 values per input index, but input indexes are processed one
 * by one. The maximum number of iterations performed is 7, as anything larger
 * would be already consumed by the 4x8 block processor. It's executed only
 * after the 4x8 block processor, in cases when the matrix column count is not
 * divisible by 8.
 *
 *  [ x x x x x x x x T U V W X Y Z ] Input Vector
 *
 *    0 1 2 3 4 5 6 7 8 9 0 1 2 3 4
 *  0 x x x x x x x x x x x x x x x  |
 *  1 x x x x x x x x x x x x x x x  |
 *  2 x x x x x x x x x x x x x x x  |
 *  3 x x x x x x x x x x x x x x x  |
 *  4 x x x x x x x x x x x x x x x  |
 *  5 x x x x x x x x x x x x x x x  |
 *  6 x x x x x x x x x x x x x x x  |
 *  7 x x x x x x x x x x x x x x x  |
 *  8 x x x x x x x x A B C D E F G  |  T * A + U * B + V * C + W * D + X * E + Y * F + Z * G
 *  9 x x x x x x x x A B C D E F G  |  T * A + U * B + V * C + W * D + X * E + Y * F + Z * G
 * 10 x x x x x x x x A B C D E F G  |  T * A + U * B + V * C + W * D + X * E + Y * F + Z * G
 * 11 x x x x x x x x A B C D E F G  |  T * A + U * B + V * C + W * D + X * E + Y * F + Z * G
 *
 */
template<typename TFVec, typename T>
static FORCE_INLINE void processBlocks4x1(const std::uint16_t* inputIndicesEndAlignedTo8,
                                          const std::uint16_t* inputIndicesEnd,
                                          const float* inputs,
                                          const T* values,
                                          std::size_t columnStride,
                                          TFVec& sum1) {
    for (const std::uint16_t* inputIndices = inputIndicesEndAlignedTo8; inputIndices < inputIndicesEnd;
         ++inputIndices, values += columnStride) {
        const TFVec inputVec{inputs[*inputIndices]};
        const TFVec blk = loadWeights<TFVec>(values, columnStride);
        accumulate(sum1, blk, inputVec);
    }
}

/*
 * Process the vertical remainder portion of the matrix that's partitionable into 4x8 blocks
 *
 * Consumes 4 x 1 values per input index, and loads 8 input indexes per
 * iteration, thus a single iteration processes 32 values. Although it
 * processes the same number of values per iteration as the 8x4 block
 * processor, it does so by having to fill 8 input vectors (one for each
 * 4 x 1 value-block), thus requiring twice the number of shuffle instructions
 * which makes it somewhat less performant than the 8x4 variant. It gets
 * executed only in cases when the matrix row count is not divisible by 8.
 *
 *  [ S T U V W X Y Z x x x ] Input Vector
 *
 *    0 1 2 3 4 5 6 7 8 9 0
 *  0 x x x x x x x x x x x  |
 *  1 x x x x x x x x x x x  |
 *  2 x x x x x x x x x x x  |
 *  3 x x x x x x x x x x x  |
 *  4 x x x x x x x x x x x  |
 *  5 x x x x x x x x x x x  |
 *  6 x x x x x x x x x x x  |
 *  7 x x x x x x x x x x x  |
 *  8 A B C D E F G H x x x  |  S * A + T * B + U * C + V * D + W * E + X * F + Y * G + Z * H
 *  9 A B C D E F G H x x x  |  S * A + T * B + U * C + V * D + W * E + X * F + Y * G + Z * H
 * 10 A B C D E F G H x x x  |  S * A + T * B + U * C + V * D + W * E + X * F + Y * G + Z * H
 * 11 A B C D E F G H x x x  |  S * A + T * B + U * C + V * D + W * E + X * F + Y * G + Z * H
 *
 */
template<typename TFVec, typename T>
static FORCE_INLINE void processBlocks4x8(const std::uint16_t* inputIndicesStart,
                                          const std::uint16_t* inputIndicesEndAlignedTo8,
                                          const std::uint16_t* inputIndicesEnd,
                                          const float* inputs,
                                          const T* values,
                                          std::size_t columnStride,
                                          float* outbuf) {
    TFVec sum1{};
    TFVec sum2{};
    TFVec sum3{};
    TFVec sum4{};
    TFVec sum5{};
    TFVec sum6{};
    TFVec sum7{};
    TFVec sum8{};
    for (const std::uint16_t* inputIndices = inputIndicesStart; inputIndices < inputIndicesEndAlignedTo8;
         inputIndices += 8ul, values += (columnStride * 8ul)) {
        const TFVec inputVec1{inputs[inputIndices[0]]};
        const TFVec inputVec2{inputs[inputIndices[1]]};
        const TFVec inputVec3{inputs[inputIndices[2]]};
        const TFVec inputVec4{inputs[inputIndices[3]]};
        const TFVec inputVec5{inputs[inputIndices[4]]};
        const TFVec inputVec6{inputs[inputIndices[5]]};
        const TFVec inputVec7{inputs[inputIndices[6]]};
        const TFVec inputVec8{inputs[inputIndices[7]]};
        const TFVec blk1 = loadWeights<TFVec>(values, columnStride);
        const TFVec blk2 = loadWeights<TFVec>(values + columnStride, columnStride);
        const TFVec blk3 = loadWeights<TFVec>(values + columnStride * 2ul, columnStride);
        const TFVec blk4 = loadWeights<TFVec>(values + columnStride * 3ul, columnStride);
        const TFVec blk5 = loadWeights<TFVec>(values + columnStride * 4ul, columnStride);
        const TFVec blk6 = loadWeights<TFVec>(values + columnStride * 5ul, columnStride);
        const TFVec blk7 = loadWeights<TFVec>(values + columnStride * 6ul, columnStride);
        const TFVec blk8 = loadWeights<TFVec>(values + columnStride * 7ul, columnStride);
        sum1 += (blk1 * inputVec1);
        sum2 += (blk2 * inputVec2);
        sum3 += (blk3 * inputVec3);
        sum4 += (blk4 * inputVec4);
        sum5 += (blk5 * inputVec5);
        sum6 += (blk6 * inputVec6);
        sum7 += (blk7 * inputVec7);
        sum8 += (blk8 * inputVec8);
    }
    // Process 4x1 horizontal remainder portion after 4x8 blocks are consumed
    processBlocks4x1(inputIndicesEndAlignedTo8, inputIndicesEnd, inputs, values, columnStride, sum1);

    sum1 += sum2;
    sum3 += sum4;
    sum5 += sum6;
    sum7 += sum8;
    sum1 += sum3;
    sum5 += sum7;
    sum1 += sum5;

    sum1.alignedStore(outbuf);
}

template<typename TFVec, typename T, bool IsSynthesized = IsSynthesizedWidth<TFVec>::value>
struct BlockProcessors {

    template<typename TStride>
    static FORCE_INLINE void blocks8x4(const std::uint16_t* inputIndicesStart,
                                       const std::uint16_t* inputIndicesEndAlignedTo4,
                                       const std::uint16_t* inputIndicesEnd,
                                       const float* inputs,
                                       const T* values,
                                       TStride columnStride,
                                       float* outbuf) {
        processBlocks8x4<TFVec>(inputIndicesStart,
                                inputIndicesEndAlignedTo4,
                                inputIndicesEnd,
                                inputs,
                                values,
                                columnStride,
                                outbuf);
    }

    static FORCE_INLINE void blocks4x8(const std::uint16_t* inputIndicesStart,
                                       const std::uint16_t* inputIndicesEndAlignedTo8,
                                       const std::uint16_t* inputIndicesEnd,
                                       const float* inputs,
                                       const T* values,
                                       std::size_t columnStride,
                                       float* outbuf) {
        processBlocks4x8<TFVec>(inputIndicesStart,
                                inputIndicesEndAlignedTo8,
                                inputIndicesEnd,
                                inputs,
                                values,
                                columnStride,
                                outbuf);
    }
};

template<typename TFVec, typename T>
struct BlockProcessors<TFVec, T, true> {

    template<typename TStride>
    static RL5_NOINLINE void blocks8x4(const std::uint16_t* inputIndicesStart,
                                       const std::uint16_t* inputIndicesEndAlignedTo4,
                                       const std::uint16_t* inputIndicesEnd,
                                       const float* inputs,
                                       const T* values,
                                       TStride columnStride,
                                       float* outbuf) {
        processBlocks8x4<TFVec>(inputIndicesStart,
                                inputIndicesEndAlignedTo4,
                                inputIndicesEnd,
                                inputs,
                                values,
                                columnStride,
                                outbuf);
    }

    static RL5_NOINLINE void blocks4x8(const std::uint16_t* inputIndicesStart,
                                       const std::uint16_t* inputIndicesEndAlignedTo8,
                                       const std::uint16_t* inputIndicesEnd,
                                       const float* inputs,
                                       const T* values,
                                       std::size_t columnStride,
                                       float* outbuf) {
        processBlocks4x8<TFVec>(inputIndicesStart,
                                inputIndicesEndAlignedTo8,
                                inputIndicesEnd,
                                inputs,
                                values,
                                columnStride,
                                outbuf);
    }
};

// A full block's 8x4 walk prefetching the weights WeightsPrefetchBytes ahead: the block walk runs it for a width with
// a distance and BlockProcessors as written for the rest, so those widths' objects stay byte-identical; a last block
// walks as written.
template<typename TFVec, typename T>
struct PrefetchingBlockProcessors {

    static FORCE_INLINE void blocks8x4(const std::uint16_t* inputIndicesStart,
                                       const std::uint16_t* inputIndicesEndAlignedTo4,
                                       const std::uint16_t* inputIndicesEnd,
                                       const float* inputs,
                                       const T* values,
                                       FullBlockStride<TFVec> /*unused*/,
                                       float* outbuf) {
        processBlocks8x4Prefetching<TFVec, T, WeightsPrefetchBytes<TFVec, T>::value>(inputIndicesStart,
                                                                                     inputIndicesEndAlignedTo4,
                                                                                     inputIndicesEnd,
                                                                                     inputs,
                                                                                     values,
                                                                                     outbuf);
    }
};

// A full block's 8x4 walk over every column of the group.
template<typename TFVec, typename T, typename TProcessors>
struct DenseFullBlock {
    const std::uint16_t* inputIndices;
    const std::uint16_t* inputIndicesEndAlignedTo4;
    const std::uint16_t* inputIndicesEnd;
    const float* inputs;

    FORCE_INLINE void operator()(const T* values, float* outbuf) const {
        TProcessors::blocks8x4(inputIndices,
                               inputIndicesEndAlignedTo4,
                               inputIndicesEnd,
                               inputs,
                               values,
                               FullBlockStride<TFVec>{},
                               outbuf);
    }

    // The block, then the half block behind it, its rows from outbuf's third vector on.
    FORCE_INLINE void operator()(const T* values, const HalfBlockBehind<TFVec, T>& behind, float* outbuf) const {
        (*this)(values, outbuf);
        walkBehind(behind.values, behind.stride, outbuf + 2ul * TFVec::size());
    }

    // The half block alone over the block's columns, ascending. Out of line, one call a group that ends so: inlined, cl
    // 14.4 compiled a rotation-order AVX kernel source in 9.4 to 9.7 s against the riding walk's 4.4 to 6.2 (x64 Release,
    // one source at a time); out of line, 8 to 17 percent under the riding walk's. Its accumulators are its own: summed
    // into the caller's through a reference, a dense evaluate of a large head ran 21 thousand more instructions (gcc 11,
    // AVX).
    RL5_NOINLINE void walkBehind(const T* first, std::size_t stride, float* outbuf) const {
        HalfBlockBehind<TFVec, T> half{first, stride};
        const std::uint16_t* columns = inputIndices;
        for (; columns < inputIndicesEndAlignedTo4; columns += 4ul) {
            half.accumulate4(TFVec{inputs[columns[0]]},
                             TFVec{inputs[columns[1]]},
                             TFVec{inputs[columns[2]]},
                             TFVec{inputs[columns[3]]});
        }
        for (; columns < inputIndicesEnd; ++columns) {
            half.accumulate1(TFVec{inputs[*columns]});
        }
        half.store(outbuf);
    }
};

// The group's last full block and the half block behind it, walked by `walk`, the rows of both written; the tag of a
// set whose walks do not sum it in the block's order instantiates no HalfBlockBehind walk.
template<typename TFVec, typename T, typename TWalk>
static FORCE_INLINE void rideHalfBlock(std::true_type /*unused*/,
                                       const TWalk& walk,
                                       const T* values,
                                       std::size_t fullBlockSize,
                                       std::size_t lastBlockStride,
                                       const std::uint16_t* outputIndices,
                                       float* outputs) {
    alignas(TFVec::alignment()) float outbuf[3ul * TFVec::size()];
    HalfBlockBehind<TFVec, T> half{values + fullBlockSize, lastBlockStride};
    walk(values, half, static_cast<float*>(outbuf));
    // The full block's rows to the block height, a constant, as its walk alone writes them, then the half block's.
    constexpr std::size_t fullBlockHeight = 2ul * TFVec::size();
    for (std::size_t i = 0ul; i < fullBlockHeight; ++i) {
        outputs[outputIndices[i]] = outbuf[i];
    }
    for (std::size_t i = fullBlockHeight; i < fullBlockHeight + lastBlockStride; ++i) {
        outputs[outputIndices[i]] = outbuf[i];
    }
}

template<typename TFVec, typename T, typename TWalk>
static FORCE_INLINE void rideHalfBlock(std::false_type /*unused*/,
                                       const TWalk& /*unused*/,
                                       const T* /*unused*/,
                                       std::size_t /*unused*/,
                                       std::size_t /*unused*/,
                                       const std::uint16_t* /*unused*/,
                                       float* /*unused*/) {
}

/*
 * Orchestrate the execution of the needed block processors for a given joint group
 *
 * The group's values lie block after block, each block column-major: block b holds its blockHeight
 * rows of every column, column c's rows contiguous. Under the 8-lane vector a group of 19 rows x 5
 * columns at block height 16 (`region`: columns 5 / 4 / 0, rows 19 / 16 / 16) is one full block and
 * a last block of 3 rows, its columns 3 rows apart (the full blocks walk at their height as a constant, the last
 * block at its rows, a run-time stride):
 *
 *   values  block 0 (16 x 5)  col 0: r0 .. r15 | col 1: r0 .. r15 | ... | col 4: r0 .. r15                 80 floats
 *           block 1 ( 3 x 5)  col 0: r16 r17 r18 | col 1: r16 r17 r18 | ... | col 4: r16 r17 r18           15 floats
 *
 *   block 0, blocks8x4: one iteration over columns 0-3, then column 4 as the 8x1 remainder
 *     in_c    = broadcast(inputs[columnIndices[c]])                 the column's control
 *     sum1   += (r0 .. r7 of c) * in_c                              two vectors per column,
 *     sum2   += (r8 .. r15 of c) * in_c                             the 8x4 iteration's into sum1 .. sum8
 *   then block 1 behind it as its HalfBlockBehind, over the same columns
 *     half   += (8 weights from column c's r16) * in_c              into the half block's four, one unaligned vector
 *                                                                   whose last five lanes are the next columns' (past
 *                                                                   column 4: the next group's or the storage's slack)
 *     outbuf[0 .. 18] -> outputs[rowIndices[0 .. 18]]              lanes 19-23 are past the column, dropped
 *
 * That is the walk of a set whose walks sum a half block behind a full block in the block's order (`Rides`); under one
 * that does not, block 1 walks blocks4x8 at its column stride, a half block alone. A last block over half the
 * block height walks blocks8x4 at its column stride, its lanes past its rows dropped; a half block with no full block
 * ahead of it, blocks4x8.
 */
template<typename TFVec, typename T, bool Prefetch, bool Rides>
static FORCE_INLINE void processJointGroupBlocks(const GroupView& jointGroup,
                                                 const std::uint16_t* columnIndices,
                                                 const std::uint16_t* rowIndices,
                                                 const float* inputs,
                                                 float* outputs) {
    using Processors = typename std::conditional<(Prefetch && (WeightsPrefetchBytes<TFVec, T>::value != 0ul)),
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
    constexpr std::size_t halfBlockHeight = TFVec::size();
    constexpr std::size_t fullBlockHeight = 2ul * TFVec::size();
    const std::size_t fullBlockSize = jointGroup.region.columns.size * fullBlockHeight;
    const std::size_t lastBlockStride = lastBlockStrideOf(region.rows.size, fullBlockHeight, kLinearPadTo);
    const std::integral_constant<bool, Rides> rides{};
    const bool halfBlockBehind = halfBlockBehindAFullBlock(region, rides);
    const std::uint16_t* const outputIndicesEndOfTwoVectorBlocks =
        halfBlockBehind ? (outputIndicesEndPaddedToSecondLastFullBlock - fullBlockHeight)
                        : outputIndicesEndPaddedToSecondLastFullBlock;
    const DenseFullBlock<TFVec, T, Processors> walk{inputIndices, inputIndicesEndAlignedTo4, inputIndicesEnd, inputs};
    // Process portion of matrix that's partitionable into 8x4 blocks
    for (; outputIndices < outputIndicesEndOfTwoVectorBlocks; outputIndices += fullBlockHeight, values += fullBlockSize) {
        alignas(TFVec::alignment()) float outbuf[fullBlockHeight];
        walk(values, static_cast<float*>(outbuf));
        for (std::size_t i = 0ul; i < fullBlockHeight; ++i) {
            outputs[outputIndices[i]] = outbuf[i];
        }
    }
    if (halfBlockBehind) {
        rideHalfBlock<TFVec, T>(rides, walk, values, fullBlockSize, lastBlockStride, outputIndices, outputs);
    } else if (outputIndices < outputIndicesEndPaddedToLastFullBlock) {
        // The last block over more than half the block height: its lanes past its rows, read past its columns, dropped
        alignas(TFVec::alignment()) float outbuf[fullBlockHeight];
        BlockProcessors<TFVec, T>::blocks8x4(inputIndices,
                                             inputIndicesEndAlignedTo4,
                                             inputIndicesEnd,
                                             inputs,
                                             values,
                                             lastBlockStride,
                                             static_cast<float*>(outbuf));
        for (std::size_t i = 0ul; i < (region.rows.size % fullBlockHeight); ++i) {
            outputs[outputIndices[i]] = outbuf[i];
        }
    } else if (outputIndices < outputIndicesEnd) {
        // Process vertical remainder portion of matrix that's partitionable into 4x8 blocks
        alignas(TFVec::alignment()) float outbuf[halfBlockHeight];
        BlockProcessors<TFVec, T>::blocks4x8(inputIndices,
                                             inputIndicesEndAlignedTo8,
                                             inputIndicesEnd,
                                             inputs,
                                             values,
                                             lastBlockStride,
                                             static_cast<float*>(outbuf));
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

// One lane's delta-matrix product over a Linear group: `inputs[columnIndices[c]]` times the group's
// values into `outputs[rowIndices[r]]`, then the rotation adapter over the outputs in the pair's layout (`Dense`).
template<typename T, class TRotation, bool Prefetch, bool Rides, bool Dense, typename... TFVecs>
void evaluateOneLane(const GroupView& jointGroup,
                     const std::uint16_t* columnIndices,
                     const std::uint16_t* rowIndices,
                     const JointConversion& conversion,
                     const float* inputs,
                     float* outputs) {
    walkBlocks<T, Prefetch, Rides, TFVecs...>(jointGroup, columnIndices, rowIndices, inputs, outputs);
    TRotation::template convert<Dense>(jointGroup, rowIndices, conversion, outputs);
}

/*
 * The active-columns walk: the same blocks over the group's nonzero columns alone
 *
 * A column whose input is exactly zero adds exactly zero to the accumulators it feeds, and no
 * accumulator ever holds a negative zero (each starts at +0 and +0 + -0 is +0; under Fast a fused
 * product below 2^-150 leaves -0, which a zero-input column's +0 product restores in the dense walk
 * alone, so the walks then differ in the sign of an exactly zero row, one value), so leaving such
 * columns out changes no bit of the result as long as every remaining column lands in the
 * accumulator the dense walk gives it, in the dense order. The dense 8x4 walk gives column c the
 * accumulator pair c % 4 up to the 4-aligned end and pair 0 past it; the 4x8 walk gives it
 * accumulator c % 8 up to the 8-aligned end and accumulator 0 past it; `columns` is ascending, so
 * each accumulator sees its columns in the dense order. A column's vectors start c column
 * strides from the block's start, the block's stride its rows a column. The identity rests on two more facts:
 * the weights are finite (a fragment RigLogic compiles has passed dna3algo::validate, whose
 * NonFiniteValue issue is an Error by default), so an omitted zero-input column's products are
 * +0 or -0 and not NaN; and the multiply-add here is the dense walk's wherever the compiler contracts
 * that in full (accumulate; LinearOneLaneKernelTest.ActiveColumnsStoreTheDenseWalksBits pins the bits
 * per build and model).
 *
 *  [ 0 T 0 0 0 X 0 Z x x x ] Input Vector      columns = { 1, 5, 7 }
 *
 *    0 1 2 3 4 5 6 7 8 9 0
 *  0 . C . . . K . O . . .  |  T * C + X * K + Z * O   (pair 1, pair 1, pair 3: as the dense walk sums them)
 *  4 . D . . . L . P . . .  |  T * D + X * L + Z * P
 *
 */
template<typename TFVec, typename T, typename TStride, typename THalf>
static FORCE_INLINE void activeBlocks8x4(const std::uint16_t* columns,
                                         std::uint32_t numColumns,
                                         std::uint32_t alignedTo4,
                                         const std::uint16_t* inputIndices,
                                         const float* inputs,
                                         const T* values,
                                         TStride columnStride,
                                         THalf& half,
                                         float* outbuf) {
    TFVec sum1{};
    TFVec sum2{};
    TFVec sum3{};
    TFVec sum4{};
    TFVec sum5{};
    TFVec sum6{};
    TFVec sum7{};
    TFVec sum8{};
    for (std::uint32_t i = 0u; i < numColumns; ++i) {
        const std::uint32_t column = columns[i];
        const TFVec inputVec{inputs[inputIndices[column]]};
        const T* at = values + static_cast<std::size_t>(column) * columnStride;
        const TFVec blk1 = loadWeights<TFVec>(at, columnStride);
        const TFVec blk2 = loadWeights<TFVec>(at + TFVec::size(), columnStride);
        switch ((column < alignedTo4) ? (column & 3u) : 0u) {
        case 0u:
            accumulate(sum1, blk1, inputVec);
            accumulate(sum2, blk2, inputVec);
            half.template accumulateListed<0u>(column, inputVec);
            break;
        case 1u:
            accumulate(sum3, blk1, inputVec);
            accumulate(sum4, blk2, inputVec);
            half.template accumulateListed<1u>(column, inputVec);
            break;
        case 2u:
            accumulate(sum5, blk1, inputVec);
            accumulate(sum6, blk2, inputVec);
            half.template accumulateListed<2u>(column, inputVec);
            break;
        default:
            accumulate(sum7, blk1, inputVec);
            accumulate(sum8, blk2, inputVec);
            half.template accumulateListed<3u>(column, inputVec);
            break;
        }
    }
    sum1 += sum3;
    sum2 += sum4;
    sum5 += sum7;
    sum6 += sum8;
    sum1 += sum5;
    sum2 += sum6;
    sum1.alignedStore(outbuf);
    sum2.alignedStore(outbuf + TFVec::size());
    half.store(outbuf + 2ul * TFVec::size());
}

template<typename TFVec, typename T>
static FORCE_INLINE void activeBlocks4x8(const std::uint16_t* columns,
                                         std::uint32_t numColumns,
                                         std::uint32_t alignedTo8,
                                         const std::uint16_t* inputIndices,
                                         const float* inputs,
                                         const T* values,
                                         std::size_t columnStride,
                                         float* outbuf) {
    TFVec sum1{};
    TFVec sum2{};
    TFVec sum3{};
    TFVec sum4{};
    TFVec sum5{};
    TFVec sum6{};
    TFVec sum7{};
    TFVec sum8{};
    for (std::uint32_t i = 0u; i < numColumns; ++i) {
        const std::uint32_t column = columns[i];
        const TFVec inputVec{inputs[inputIndices[column]]};
        const TFVec blk = loadWeights<TFVec>(values + static_cast<std::size_t>(column) * columnStride, columnStride);
        switch ((column < alignedTo8) ? (column & 7u) : 0u) {
        case 0u:
            accumulate(sum1, blk, inputVec);
            break;
        case 1u:
            accumulate(sum2, blk, inputVec);
            break;
        case 2u:
            accumulate(sum3, blk, inputVec);
            break;
        case 3u:
            accumulate(sum4, blk, inputVec);
            break;
        case 4u:
            accumulate(sum5, blk, inputVec);
            break;
        case 5u:
            accumulate(sum6, blk, inputVec);
            break;
        case 6u:
            accumulate(sum7, blk, inputVec);
            break;
        default:
            accumulate(sum8, blk, inputVec);
            break;
        }
    }
    sum1 += sum2;
    sum3 += sum4;
    sum5 += sum6;
    sum7 += sum8;
    sum1 += sum3;
    sum5 += sum7;
    sum1 += sum5;
    sum1.alignedStore(outbuf);
}

// The active block processors as BlockProcessors: inlined for the native vectors, out of line for the
// synthesized widths.
template<typename TFVec, typename T, bool IsSynthesized = IsSynthesizedWidth<TFVec>::value>
struct ActiveBlockProcessors {

    template<typename TStride, typename THalf>
    static FORCE_INLINE void blocks8x4(const std::uint16_t* columns,
                                       std::uint32_t numColumns,
                                       std::uint32_t alignedTo4,
                                       const std::uint16_t* inputIndices,
                                       const float* inputs,
                                       const T* values,
                                       TStride columnStride,
                                       THalf& half,
                                       float* outbuf) {
        activeBlocks8x4<TFVec>(columns, numColumns, alignedTo4, inputIndices, inputs, values, columnStride, half, outbuf);
    }

    static FORCE_INLINE void blocks4x8(const std::uint16_t* columns,
                                       std::uint32_t numColumns,
                                       std::uint32_t alignedTo8,
                                       const std::uint16_t* inputIndices,
                                       const float* inputs,
                                       const T* values,
                                       std::size_t columnStride,
                                       float* outbuf) {
        activeBlocks4x8<TFVec>(columns, numColumns, alignedTo8, inputIndices, inputs, values, columnStride, outbuf);
    }
};

template<typename TFVec, typename T>
struct ActiveBlockProcessors<TFVec, T, true> {

    template<typename TStride, typename THalf>
    static RL5_NOINLINE void blocks8x4(const std::uint16_t* columns,
                                       std::uint32_t numColumns,
                                       std::uint32_t alignedTo4,
                                       const std::uint16_t* inputIndices,
                                       const float* inputs,
                                       const T* values,
                                       TStride columnStride,
                                       THalf& half,
                                       float* outbuf) {
        activeBlocks8x4<TFVec>(columns, numColumns, alignedTo4, inputIndices, inputs, values, columnStride, half, outbuf);
    }

    static RL5_NOINLINE void blocks4x8(const std::uint16_t* columns,
                                       std::uint32_t numColumns,
                                       std::uint32_t alignedTo8,
                                       const std::uint16_t* inputIndices,
                                       const float* inputs,
                                       const T* values,
                                       std::size_t columnStride,
                                       float* outbuf) {
        activeBlocks4x8<TFVec>(columns, numColumns, alignedTo8, inputIndices, inputs, values, columnStride, outbuf);
    }
};

// A full block's 8x4 walk over the group's listed columns, `half` its third vector.
template<typename TFVec, typename T>
struct ActiveFullBlock {
    const std::uint16_t* columns;
    std::uint32_t numColumns;
    std::uint32_t alignedTo4;
    const std::uint16_t* inputIndices;
    const float* inputs;

    template<typename THalf>
    FORCE_INLINE void operator()(const T* values, THalf& half, float* outbuf) const {
        ActiveBlockProcessors<TFVec, T>::blocks8x4(columns,
                                                   numColumns,
                                                   alignedTo4,
                                                   inputIndices,
                                                   inputs,
                                                   values,
                                                   FullBlockStride<TFVec>{},
                                                   half,
                                                   outbuf);
    }
};

// processJointGroupBlocks over the group's nonzero columns (`columns`, ascending, `numColumns` of them, at least one).
// Out of line: inlined into evaluateOneLaneActive, its registers were saved for every group of a frame, the groups with
// no listed column too (callgrind, gcc 11, a neutral frame of rig46113e under SSE: 292 instructions over the walk with
// no ride inlined, 1,030 under it out of line).
template<typename TFVec, typename T, bool Rides>
static RL5_NOINLINE void processJointGroupBlocksActive(const GroupView& jointGroup,
                                                       const std::uint16_t* columnIndices,
                                                       const std::uint16_t* rowIndices,
                                                       const std::uint16_t* columns,
                                                       std::uint32_t numColumns,
                                                       const float* inputs,
                                                       float* outputs) {
    const Region& region = jointGroup.region;
    const T* values = static_cast<const T*>(jointGroup.values);
    const std::uint16_t* const inputIndices = columnIndices;
    const std::uint16_t* outputIndices = rowIndices;
    const std::uint16_t* const outputIndicesEnd = outputIndices + region.rows.size;
    const std::uint16_t* const outputIndicesEndPaddedToLastFullBlock = outputIndices + region.rows.sizePaddedToLastFullBlock;
    const std::uint16_t* const outputIndicesEndPaddedToSecondLastFullBlock =
        outputIndices + region.rows.sizePaddedToSecondLastFullBlock;
    constexpr std::size_t halfBlockHeight = TFVec::size();
    constexpr std::size_t fullBlockHeight = 2ul * TFVec::size();
    const std::size_t fullBlockSize = jointGroup.region.columns.size * fullBlockHeight;
    const std::size_t lastBlockStride = lastBlockStrideOf(region.rows.size, fullBlockHeight, kLinearPadTo);
    const std::integral_constant<bool, Rides> rides{};
    const bool halfBlockBehind = halfBlockBehindAFullBlock(region, rides);
    const std::uint16_t* const outputIndicesEndOfTwoVectorBlocks =
        halfBlockBehind ? (outputIndicesEndPaddedToSecondLastFullBlock - fullBlockHeight)
                        : outputIndicesEndPaddedToSecondLastFullBlock;
    const ActiveFullBlock<TFVec, T> walk{columns, numColumns, region.columns.sizeAlignedTo4, inputIndices, inputs};
    for (; outputIndices < outputIndicesEndOfTwoVectorBlocks; outputIndices += fullBlockHeight, values += fullBlockSize) {
        alignas(TFVec::alignment()) float outbuf[fullBlockHeight];
        NoHalfBlock<TFVec, T> none;
        walk(values, none, static_cast<float*>(outbuf));
        for (std::size_t i = 0ul; i < fullBlockHeight; ++i) {
            outputs[outputIndices[i]] = outbuf[i];
        }
    }
    if (halfBlockBehind) {
        rideHalfBlock<TFVec, T>(rides, walk, values, fullBlockSize, lastBlockStride, outputIndices, outputs);
    } else if (outputIndices < outputIndicesEndPaddedToLastFullBlock) {
        alignas(TFVec::alignment()) float outbuf[fullBlockHeight];
        NoHalfBlock<TFVec, T> none;
        ActiveBlockProcessors<TFVec, T>::blocks8x4(columns,
                                                   numColumns,
                                                   region.columns.sizeAlignedTo4,
                                                   inputIndices,
                                                   inputs,
                                                   values,
                                                   lastBlockStride,
                                                   none,
                                                   static_cast<float*>(outbuf));
        for (std::size_t i = 0ul; i < (region.rows.size % fullBlockHeight); ++i) {
            outputs[outputIndices[i]] = outbuf[i];
        }
    } else if (outputIndices < outputIndicesEnd) {
        alignas(TFVec::alignment()) float outbuf[halfBlockHeight];
        ActiveBlockProcessors<TFVec, T>::blocks4x8(columns,
                                                   numColumns,
                                                   region.columns.sizeAlignedTo8,
                                                   inputIndices,
                                                   inputs,
                                                   values,
                                                   lastBlockStride,
                                                   static_cast<float*>(outbuf));
        const auto maskOffStart = static_cast<std::size_t>(outputIndicesEnd - outputIndices);
        for (std::size_t i = 0; i < maskOffStart; ++i) {
            outputs[outputIndices[i]] = outbuf[i];
        }
    }
}

template<typename T, bool Rides, typename TFVec>
static FORCE_INLINE void walkBlocksActive(const GroupView& jointGroup,
                                          const std::uint16_t* columnIndices,
                                          const std::uint16_t* rowIndices,
                                          const std::uint16_t* columns,
                                          std::uint32_t numColumns,
                                          const float* inputs,
                                          float* outputs) {
    processJointGroupBlocksActive<TFVec, T, Rides>(jointGroup, columnIndices, rowIndices, columns, numColumns, inputs, outputs);
}

template<typename T, bool Rides, typename TFVec, typename TFNext, typename... TFRest>
static FORCE_INLINE void walkBlocksActive(const GroupView& jointGroup,
                                          const std::uint16_t* columnIndices,
                                          const std::uint16_t* rowIndices,
                                          const std::uint16_t* columns,
                                          std::uint32_t numColumns,
                                          const float* inputs,
                                          float* outputs) {
    if (jointGroup.blockHeight == 2u * static_cast<std::uint32_t>(TFVec::size())) {
        processJointGroupBlocksActive<TFVec, T, Rides>(jointGroup,
                                                       columnIndices,
                                                       rowIndices,
                                                       columns,
                                                       numColumns,
                                                       inputs,
                                                       outputs);
    } else {
        walkBlocksActive<T, Rides, TFNext, TFRest...>(jointGroup,
                                                      columnIndices,
                                                      rowIndices,
                                                      columns,
                                                      numColumns,
                                                      inputs,
                                                      outputs);
    }
}

// evaluateOneLane over the group's nonzero columns alone: `columns` ascending, every column not listed
// reading a zero input; bit-identical to evaluateOneLane over the same inputs.
template<typename T, class TRotation, bool Rides, bool Dense, typename... TFVecs>
void evaluateOneLaneActive(const GroupView& jointGroup,
                           const std::uint16_t* columnIndices,
                           const std::uint16_t* rowIndices,
                           const JointConversion& conversion,
                           const std::uint16_t* columns,
                           std::uint32_t numColumns,
                           const float* inputs,
                           float* outputs) {
    // A group with no listed column writes its zeros ahead of the walk, which then sets up nothing for it, eight rows a
    // step of a constant length: a row a step, gcc 11 held `outputs` on the stack and reloaded it for every row under
    // AVX (callgrind, a neutral frame of rig46113e: 1,744 instructions over the walk with the zeros inside it).
    if (numColumns == 0u) {
        constexpr std::ptrdiff_t zerosAStep = 8;
        const std::uint16_t* row = rowIndices;
        const std::uint16_t* const rowsEnd = rowIndices + jointGroup.region.rows.size;
        for (; (rowsEnd - row) >= zerosAStep; row += zerosAStep) {
            for (std::ptrdiff_t i = 0; i < zerosAStep; ++i) {
                outputs[row[i]] = 0.0f;
            }
        }
        for (; row != rowsEnd; ++row) {
            outputs[*row] = 0.0f;
        }
        TRotation::template convertZeros<Dense>(jointGroup, rowIndices, conversion, outputs);
        return;
    }
    walkBlocksActive<T, Rides, TFVecs...>(jointGroup, columnIndices, rowIndices, columns, numColumns, inputs, outputs);
    TRotation::template convert<Dense>(jointGroup, rowIndices, conversion, outputs);
}

}  // namespace linear

}  // namespace rl5
