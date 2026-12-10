// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Endianness.h"
#include "n2io/Macros.h"
#include "n2io/TypeDefs.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstddef>
#include <cstdint>
#include <cstring>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// fnv1a64qword - FNV-1a 64 applied per 8-byte qword instead of per byte
// (same prime and offset basis; the <8-byte tail runs byte-at-a-time). The
// multiply chain stops being the bottleneck: ~500 MB/s -> ~5-8 GB/s on x86.
//
// `seed` chains disjoint regions: `h = fnv1a64qword(p1, n1); h = fnv1a64qword(p2, n2, h);`
// equals the contiguous hash only when every region but the last is a
// multiple of 8 bytes.
//
// Threat model: NON-CRYPTOGRAPHIC. Detects accidental corruption (bit
// flips, disk errors, partial writes) of a region whose extent the manifest
// fixes - the length itself is never mixed in; does NOT resist forgery. Per-qword
// mixing propagates a difference only toward higher bits, so damage
// confined to the high bits of two qwords can cancel (checksum-grade, not
// byte-FNV-grade); any damage to a single qword is always detected. Memory
// safety against hostile blobs comes from the STRUCTURAL validators,
// independent of any hash; `isValidHash` is an integrity gate, not a
// tamper gate. Adversarial sources need an out-of-band cryptographic
// check (signed manifest etc.).

inline HashType fnv1a64seed() {
    return 0xCBF29CE484222325ull;
}

// Each qword is interpreted as LITTLE-ENDIAN so the hash is a pure function
// of the bytes across hosts of either order; little-endian is pinned so the
// common case hashes with no per-qword swap.
#if !defined(N2IO_TARGET_LITTLE_ENDIAN) && !defined(N2IO_TARGET_BIG_ENDIAN)
    #error "n2io/Endianness.h could not detect the target byte order; fnv1a64qword's qword interpretation would be undefined."
#endif

inline HashType fnv1a64qword(const std::uint8_t* data, std::size_t size, HashType seed = fnv1a64seed()) {
    constexpr HashType kPrime = 0x00000100000001B3ull;
    HashType h = seed;

    const std::size_t qwords = size / 8;
    for (std::size_t i = 0; i < qwords; ++i) {
        HashType word;
        std::memcpy(&word, data + i * 8, sizeof(HashType));
#if defined(N2IO_TARGET_BIG_ENDIAN)
        word = bswap(word);
#endif
        h ^= word;
        h *= kPrime;
    }

    for (std::size_t i = qwords * 8; i < size; ++i) {
        h ^= static_cast<HashType>(data[i]);
        h *= kPrime;
    }
    return h;
}

inline HashType fnv1a64qword(const char* data, std::size_t size, HashType seed = fnv1a64seed()) {
    return fnv1a64qword(reinterpret_cast<const std::uint8_t*>(data), size, seed);
}

}  // namespace n2io
