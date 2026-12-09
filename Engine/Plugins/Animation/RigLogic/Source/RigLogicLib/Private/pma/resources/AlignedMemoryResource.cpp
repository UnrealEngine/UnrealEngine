// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "pma/resources/AlignedMemoryResource.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>

#if defined(__linux__) || defined(__APPLE__)
    #include <stdlib.h>
#elif defined(_MSC_VER) || defined(__ANDROID__)
    #include <malloc.h>
#endif

// PMA_ALIGNED_FALLBACK selects the portable fallback below where a platform allocator exists.
#if defined(PMA_ALIGNED_FALLBACK)
#elif defined(__ANDROID__)
    #define ALIGNED_ALLOC(ptr, alignment, size) ptr = ::memalign(alignment, size)
    #define ALIGNED_FREE(ptr) ::free(ptr)
#elif defined(__cplusplus) && (__cplusplus >= 201703L) &&                                                                        \
    (defined(_GLIBCXX_HAVE_ALIGNED_ALLOC) || defined(_LIBCPP_HAS_ALIGNED_ALLOC) || defined(_LIBCPP_HAS_C11_FEATURES))
    #define ALIGNED_ALLOC(ptr, alignment, size)                                                                                  \
        ptr = std::aligned_alloc(alignment, (size % alignment == 0) ? size : (size + alignment - (size % alignment)))
    #define ALIGNED_FREE(ptr) std::free(ptr)
#elif ((defined(_POSIX_VERSION) && (_POSIX_VERSION >= 200112L)) || defined(__linux__) || defined(__APPLE__))
    #define ALIGNED_ALLOC(ptr, alignment, size)                                                                                  \
        if (::posix_memalign(&(ptr), alignment, size))                                                                           \
        (ptr) = nullptr
    #define ALIGNED_FREE(ptr) ::free(ptr)
#elif defined(_MSC_VER)
    #define ALIGNED_ALLOC(ptr, alignment, size) ptr = _aligned_malloc(size, alignment)
    #define ALIGNED_FREE(ptr) _aligned_free(ptr)
#endif

#if !defined(ALIGNED_ALLOC)
namespace {

// The address malloc returned is stored in the pointer-sized room just ahead of the aligned block, so every
// alignment the resource accepts is freed from the address allocated.
void* alignedAlloc(std::size_t size, std::size_t alignment) {
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory,cppcoreguidelines-no-malloc,hicpp-no-malloc)
    char* pUnalignedChunk = static_cast<char*>(std::malloc(size + alignment + sizeof(char*)));
    if (pUnalignedChunk == nullptr) {
        return nullptr;
    }
    const std::uintptr_t mask = alignment - 1u;
    const std::uintptr_t room = reinterpret_cast<std::uintptr_t>(pUnalignedChunk) + sizeof(char*);
    char* pAlignedChunk = pUnalignedChunk + sizeof(char*) + (((room + mask) & ~mask) - room);
    std::memcpy(pAlignedChunk - sizeof(char*), &pUnalignedChunk, sizeof(char*));
    return pAlignedChunk;
}

void alignedFree(void* ptr) {
    if (ptr != nullptr) {
        char* pUnalignedChunk = nullptr;
        std::memcpy(&pUnalignedChunk, static_cast<char*>(ptr) - sizeof(char*), sizeof(char*));
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory,cppcoreguidelines-no-malloc,hicpp-no-malloc)
        std::free(pUnalignedChunk);
    }
}

}  // namespace

    #define ALIGNED_ALLOC(ptr, alignment, size) ptr = alignedAlloc(size, alignment)
    #define ALIGNED_FREE(ptr) alignedFree(ptr)
#endif

namespace pma {

void* AlignedMemoryResource::allocate(std::size_t size, std::size_t alignment) {
    // posix_memalign and _aligned_malloc refuse an alignment that is not a power of two (the latter through the
    // invalid parameter handler), aligned_alloc and memalign need not: every branch refuses it here.
    if ((alignment == 0u) || ((alignment & (alignment - 1u)) != 0u)) {
        return nullptr;
    }
    // posix_memalign refuses an alignment below the size of a pointer; the larger power of two satisfies the smaller.
    if (alignment < sizeof(void*)) {
        alignment = sizeof(void*);
    }
    // The largest total a branch adds to the size is the fallback's alignment and stored address: a size that total
    // would wrap is refused on every branch before an allocator sees the wrapped small size.
    if (size > std::numeric_limits<std::size_t>::max() - alignment - sizeof(void*)) {
        return nullptr;
    }
    // posix_memalign, aligned_alloc and _aligned_malloc may return nullptr for a size of 0.
    if (size == 0u) {
        size = 1u;
    }
    void* ptr;
    ALIGNED_ALLOC(ptr, alignment, size);
    return ptr;
}

void AlignedMemoryResource::deallocate(void* ptr, std::size_t /*unused*/, std::size_t /*unused*/) {
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory,cppcoreguidelines-no-malloc,hicpp-no-malloc)
    ALIGNED_FREE(ptr);
}

}  // namespace pma
