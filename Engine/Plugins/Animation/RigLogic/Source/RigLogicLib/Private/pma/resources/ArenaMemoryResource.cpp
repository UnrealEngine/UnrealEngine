// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "pma/resources/ArenaMemoryResource.h"

#include "pma/PolyAllocator.h"
#include "pma/ScopedPtr.h"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>

namespace pma {

namespace {

template<typename T>
constexpr std::size_t alignedSize() {
    return ((sizeof(T) + alignof(std::max_align_t) - 1ul) / alignof(std::max_align_t)) * alignof(std::max_align_t);
}

// The bytes from ptr to the next multiple of a power-of-two alignment; no sum, so nothing wraps.
inline std::size_t alignmentCorrection(const char* ptr, std::size_t alignment) {
    return (0u - reinterpret_cast<std::uintptr_t>(ptr)) & (alignment - 1ul);
}

// Whether a request of requestSize at alignment, starting at or after ptr, ends at or before end; compared as the
// space left, which neither the request size nor the alignment can wrap.
inline bool accommodates(const char* ptr, const char* end, std::size_t requestSize, std::size_t alignment) {
    const auto space = static_cast<std::size_t>(end - ptr);
    const std::size_t correction = alignmentCorrection(ptr, alignment);
    return (correction <= space) && (requestSize <= (space - correction));
}

// At the head of the block that holds its region: a region and its record are one upstream allocation, and the
// region's bytes start after the record's alignedSize, aligned for max_align_t.
struct Arena {
    Arena* previous;
    // The region's bytes, the record not included.
    std::size_t size;

    // No block is larger, its record included: the distance between two of its addresses must be a std::ptrdiff_t.
    static constexpr std::size_t maxSize() {
        return static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max());
    }

    char* begin() {
        return reinterpret_cast<char*>(this) + alignedSize<Arena>();
    }

    char* end() {
        return begin() + size;
    }
};

// Sizes are exact up to 2^53. A product that rounds to zero or below, or is not a number, gives an empty region;
// one at or past Arena::maxSize() saturates to it, a size the arena refuses.
inline std::size_t scaleRegionSize(std::size_t size, float growthFactor) {
    const double scaled = std::round(static_cast<double>(size) * static_cast<double>(growthFactor));
    if (!(scaled > 0.0)) {
        return 0ul;
    }
    if (scaled >= static_cast<double>(Arena::maxSize())) {
        return Arena::maxSize();
    }
    return static_cast<std::size_t>(scaled);
}

}  // namespace

class ArenaMemoryResource::Impl {
public:
    static Impl* create(std::size_t initialSize_, std::size_t regionSize_, float growthFactor_, MemoryResource* upstream_) {
        if (upstream_ == nullptr) {
            return nullptr;
        }
        PolyAllocator<Impl> alloc{upstream_};
        return alloc.newObject(initialSize_, regionSize_, growthFactor_, upstream_);
    }

    static void destroy(Impl* instance) {
        PolyAllocator<Impl> alloc{instance->upstream};
        alloc.deleteObject(instance);
    }

    Impl(std::size_t initialSize_, std::size_t regionSize_, float growthFactor_, MemoryResource* upstream_) :
        arenas{nullptr},
        initialArena{nullptr},
        oversizedArenas{nullptr},
        regionSize{regionSize_},
        growthFactor{growthFactor_},
        upstream{upstream_},
        ptr{nullptr} {
        assert(upstream != nullptr);
        // A refused initial region leaves the arena holding none: the first request asks for `regionSize`.
        ptr = allocateArena(initialSize_, &arenas);
        initialArena = arenas;
    }

    ~Impl() {
        releaseArenas(arenas);
        releaseArenas(oversizedArenas);
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    void* allocate(std::size_t size, std::size_t alignment) {
        if ((alignment == 0ul) || ((alignment & (alignment - 1ul)) != 0ul)) {
            return nullptr;
        }
        if (fitsCurrentArena(size, alignment)) {
            return allocateFromCurrentArena(size, alignment);
        }
        const std::size_t newArenaSize = nextArenaSize();
        // A region starts max_align_t-aligned, so only a wider alignment can need padding, of at most the difference.
        const std::size_t regionAlignment = alignof(std::max_align_t);
        const std::size_t padding = (alignment > regionAlignment) ? (alignment - regionAlignment) : 0ul;
        if ((newArenaSize < size) || ((newArenaSize - size) < padding)) {
            // Sized to hold the request at any address newRegion keeps, which is aligned for the record alone.
            const std::size_t ownPadding = (alignment > alignof(Arena)) ? (alignment - alignof(Arena)) : 0ul;
            if (size > (Arena::maxSize() - ownPadding)) {
                return nullptr;
            }
            char* const block = allocateArena(size + ownPadding, &oversizedArenas);
            return (block == nullptr) ? nullptr : (block + alignmentCorrection(block, alignment));
        }
        // `ptr` is assigned only once the new region holds the request: a refusal leaves the arena as it was.
        char* const begin = allocateArena(newArenaSize, &arenas);
        if (begin == nullptr) {
            return nullptr;
        }
        // Less aligned than asked, the region cannot hold the request.
        if (!accommodates(begin, arenas->end(), size, alignment)) {
            releaseArena(&arenas);
            return nullptr;
        }
        // A replaced region nothing was taken from is released.
        if ((arenas->previous != nullptr) && (arenas->previous->begin() == ptr)) {
            releaseArena(&arenas->previous);
        }
        ptr = begin;
        return allocateFromCurrentArena(size, alignment);
    }

    MemoryResource* getUpstreamMemoryResource() const {
        return upstream;
    }

private:
    // `regionSize` while the arena holds no region or the initial one is the newest, then the newest one scaled by
    // the growth factor: a refused or replaced initial region leaves the growth sequence where it would be.
    std::size_t nextArenaSize() const {
        const bool isFirstAdditional = (arenas == nullptr) || (arenas == initialArena);
        return isFirstAdditional ? regionSize : scaleRegionSize(arenas->size, growthFactor);
    }

    bool fitsCurrentArena(std::size_t size, std::size_t alignment) const {
        return (arenas != nullptr) && accommodates(ptr, arenas->end(), size, alignment);
    }

    // Only for a request the current region holds.
    void* allocateFromCurrentArena(std::size_t size, std::size_t alignment) {
        char* const pAligned = ptr + alignmentCorrection(ptr, alignment);
        ptr = pAligned + size;
        return pAligned;
    }

    // A new region's first byte, linked as the newest of `chain`; nullptr, the chain as it was, if refused.
    char* allocateArena(std::size_t size, Arena** chain) {
        Arena* const region = newRegion(size);
        if (region == nullptr) {
            return nullptr;
        }
        region->previous = *chain;
        *chain = region;
        return region->begin();
    }

    // nullptr, nothing asked, when the block would pass Arena::maxSize() (an upstream that rounds a size up to its
    // alignment can wrap it to a small one and return a pointer); nullptr, nothing kept, when the upstream refuses
    // the block or gives one its record cannot head.
    Arena* newRegion(std::size_t size) {
        if (size > (Arena::maxSize() - alignedSize<Arena>())) {
            return nullptr;
        }
        void* const block = upstream->allocate(alignedSize<Arena>() + size, alignof(std::max_align_t));
        if (block == nullptr) {
            return nullptr;
        }
        if (alignmentCorrection(static_cast<char*>(block), alignof(Arena)) != 0ul) {
            upstream->deallocate(block, alignedSize<Arena>() + size, alignof(std::max_align_t));
            return nullptr;
        }
        return new (block) Arena{nullptr, size};
    }

    void releaseRegion(Arena* region) {
        upstream->deallocate(region, alignedSize<Arena>() + region->size, alignof(std::max_align_t));
    }

    // Unlinks the region `*link` names from its chain and releases it.
    void releaseArena(Arena** link) {
        Arena* const region = *link;
        *link = region->previous;
        if (region == initialArena) {
            initialArena = nullptr;
        }
        releaseRegion(region);
    }

    void releaseArenas(Arena* last) {
        while (last != nullptr) {
            Arena* const previous = last->previous;
            releaseRegion(last);
            last = previous;
        }
    }

private:
    // Newest first.
    Arena* arenas;
    // The constructor's region while the arena holds it; nullptr once refused or replaced.
    Arena* initialArena;
    // Regions of a single request each, outside the growth chain `arenas` holds.
    Arena* oversizedArenas;
    std::size_t regionSize;
    float growthFactor;
    MemoryResource* upstream;
    char* ptr;
};

ArenaMemoryResource::ArenaMemoryResource(std::size_t initialSize,
                                         std::size_t regionSize,
                                         float growthFactor,
                                         MemoryResource* upstream) :
    pImpl{makeScoped<Impl, FactoryCreate, FactoryDestroy>(initialSize, regionSize, growthFactor, upstream)} {
}

ArenaMemoryResource::ArenaMemoryResource(std::size_t regionSize, float growthFactor, MemoryResource* upstream) :
    ArenaMemoryResource{regionSize, regionSize, growthFactor, upstream} {
}

ArenaMemoryResource::ArenaMemoryResource(std::size_t regionSize, MemoryResource* upstream) :
    ArenaMemoryResource{regionSize, regionSize, 1.0f, upstream} {
}

ArenaMemoryResource::~ArenaMemoryResource() = default;
ArenaMemoryResource::ArenaMemoryResource(ArenaMemoryResource&&) = default;
ArenaMemoryResource& ArenaMemoryResource::operator=(ArenaMemoryResource&&) = default;

void* ArenaMemoryResource::allocate(std::size_t size, std::size_t alignment) {
    return pImpl->allocate(size, alignment);
}

void ArenaMemoryResource::deallocate(void* /*unused*/, std::size_t /*unused*/, std::size_t /*unused*/) {
    // No-op
}

MemoryResource* ArenaMemoryResource::getUpstreamMemoryResource() const {
    return pImpl->getUpstreamMemoryResource();
}

}  // namespace pma
