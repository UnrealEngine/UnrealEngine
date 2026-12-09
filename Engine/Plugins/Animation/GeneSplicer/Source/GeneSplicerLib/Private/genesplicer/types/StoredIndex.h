// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <type_traits>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

// Every dimension, row index and offset a dumped pool stores is written as this fixed 8-byte type. The members holding
// them are std::size_t, whose width follows the host (4 bytes on Win32), so writing them raw would make a blob
// unreadable by a build of the other width. On 64-bit hosts the widths agree and StoredIndices passes the container
// straight through - no copy; only a narrower host converts through a temporary, clamping values it cannot represent
// so the shape checks (hasValidShape, hasValidRowRange) refuse them instead of indexing with a truncation.
using StoredIndex = std::uint64_t;

template<typename TIndex>
typename std::enable_if<(sizeof(TIndex) >= sizeof(StoredIndex)), TIndex>::type fromStoredIndex(StoredIndex value) {
    static_assert(std::is_unsigned<TIndex>::value, "Only unsigned integral indices are stored as StoredIndex.");
    return value;
}

template<typename TIndex>
typename std::enable_if<(sizeof(TIndex) < sizeof(StoredIndex)), TIndex>::type fromStoredIndex(StoredIndex value) {
    static_assert(std::is_unsigned<TIndex>::value, "Only unsigned integral indices are stored as StoredIndex.");
    constexpr StoredIndex maximum = std::numeric_limits<TIndex>::max();
    return static_cast<TIndex>(std::min(value, maximum));
}

// Stores a container of indices with every element as StoredIndex. The caller decides which containers hold indices;
// on a 32-bit host std::size_t is the same type as std::uint32_t, so the element type could not tell an index from a
// plain 32-bit value.
struct StoredIndices {

    template<class Archive,
             typename T,
             class Allocator,
             typename std::enable_if<(sizeof(T) >= sizeof(StoredIndex)), int>::type = 0>
    static void save(Archive& archive, std::vector<T, Allocator>& indices) {
        static_assert(std::is_unsigned<T>::value, "Only unsigned integral indices are stored as StoredIndex.");
        archive(indices);
    }

    template<class Archive,
             typename T,
             class Allocator,
             typename std::enable_if<(sizeof(T) < sizeof(StoredIndex)), int>::type = 0>
    static void save(Archive& archive, std::vector<T, Allocator>& indices) {
        static_assert(std::is_unsigned<T>::value, "Only unsigned integral indices are stored as StoredIndex.");
        using StoredAllocator = typename std::allocator_traits<Allocator>::template rebind_alloc<StoredIndex>;
        std::vector<StoredIndex, StoredAllocator> stored{indices.begin(),
                                                         indices.end(),
                                                         StoredAllocator{indices.get_allocator()}};
        archive(stored);
    }

    template<class Archive,
             typename T,
             class Allocator,
             typename std::enable_if<(sizeof(T) >= sizeof(StoredIndex)), int>::type = 0>
    static void load(Archive& archive, std::vector<T, Allocator>& indices) {
        static_assert(std::is_unsigned<T>::value, "Only unsigned integral indices are stored as StoredIndex.");
        archive(indices);
    }

    template<class Archive,
             typename T,
             class Allocator,
             typename std::enable_if<(sizeof(T) < sizeof(StoredIndex)), int>::type = 0>
    static void load(Archive& archive, std::vector<T, Allocator>& indices) {
        static_assert(std::is_unsigned<T>::value, "Only unsigned integral indices are stored as StoredIndex.");
        using StoredAllocator = typename std::allocator_traits<Allocator>::template rebind_alloc<StoredIndex>;
        std::vector<StoredIndex, StoredAllocator> stored{StoredAllocator{indices.get_allocator()}};
        archive(stored);
        indices.resize(stored.size());
        std::transform(stored.begin(), stored.end(), indices.begin(), [](StoredIndex value) {
            return fromStoredIndex<T>(value);
        });
    }
};

}  // namespace gs4
