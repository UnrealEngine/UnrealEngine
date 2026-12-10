// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Image.h"
#include "n2io/Macros.h"
#include "n2io/TypeDefs.h"
#include "n2io/Types.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

static constexpr std::uint32_t sid4(const char* name) {
    // Through unsigned char first: a signed `char` >= 0x80 would sign-extend
    // and corrupt the FourCC.
    return ((static_cast<std::uint32_t>(static_cast<unsigned char>(name[3])) << 24u) +
            (static_cast<std::uint32_t>(static_cast<unsigned char>(name[2])) << 16u) +
            (static_cast<std::uint32_t>(static_cast<unsigned char>(name[1])) << 8u) +
            (static_cast<std::uint32_t>(static_cast<unsigned char>(name[0])) << 0u));
}

static constexpr std::uint32_t rev(std::uint16_t generation, std::uint16_t version) {
    return (static_cast<std::uint32_t>(generation) << 16u) + static_cast<std::uint32_t>(version);
}

static constexpr std::uint16_t high16(std::uint32_t packed) {
    return static_cast<std::uint16_t>(packed >> 16u);
}

static constexpr std::uint16_t low16(std::uint32_t packed) {
    return static_cast<std::uint16_t>(packed & 0x0000FFFFu);
}

// Round up to a multiple of `alignment` (non-zero by a guard).
template<typename T>
constexpr T aligned(T unalignedSize, T alignment) {
    return ((unalignedSize + alignment - 1) / impl::guarded(alignment != T{0}, alignment)) * alignment;
}

template<typename T>
inline SizeType sizeOf() {
    static_assert(sizeof(T) <= std::numeric_limits<SizeType>::max(), "Exceeding maximum supported size.");
    return sizeof(T);
}

// Byte-domain ceiling for one slot / region: a slot up to this many bytes
// still fits RelOffType after alignment round-up (the subtraction is the
// round-up slack), and the running-sum gates keep region totals within it.
static constexpr SizeType kMaxSlotBytes = static_cast<SizeType>(std::numeric_limits<RelOffType>::max()) - N2IO_DEFAULT_ALIGNMENT;

// Write-side byte-sizing gate: the longest Array<U> whose aligned slot still
// fits the RelOffType domain. Captured wherever a column's element type is known so
// every mutation planner refuses with one compare BEFORE mutating. The
// read-side validators keep their own arithmetic by design.
template<typename U>
constexpr LengthType maxArrayLength() {
    return kMaxSlotBytes / sizeof(U);
}

template<typename T>
inline SizeType alignOf() {
    static_assert(alignof(T) <= std::numeric_limits<SizeType>::max(), "Exceeding maximum supported alignment.");
    return alignof(T);
}

template<typename T>
inline T* viewAs(char* ptr) {
    assert(reinterpret_cast<std::uintptr_t>(ptr) % alignof(T) == 0);
    return reinterpret_cast<T*>(ptr);
}

template<typename T>
inline const T* viewAs(const char* ptr) {
    return viewAs<T>(const_cast<char*>(ptr));
}

// Absolute offset of `member` against an already-resolved image base:
// `Image::get` is a non-inlinable virtual, so walks over many fields resolve
// the base once and use this overload.
template<typename T>
inline AbsOffType offsetOf(const char* base, const T& member) {
    const char* mptr = reinterpret_cast<const char*>(std::addressof(member));
    assert(mptr >= base);
    const auto delta = mptr - base;
    assert(delta >= 0);
    return static_cast<AbsOffType>(delta);
}

template<typename T>
inline AbsOffType offsetOf(const Image* image, const T& member) {
    const char* base = image->get(0);
    // Upper-bound check the base-only overload cannot make (no size).
    assert(reinterpret_cast<const char*>(std::addressof(member)) + sizeof(T) <= (base + image->size()));
    return offsetOf(base, member);
}

}  // namespace n2io
