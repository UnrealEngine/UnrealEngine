// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "pma/Defs.h"
#include "pma/MemoryResource.h"
#include "pma/ScopedPtr.h"

#include <cstddef>

namespace pma {

/**
    @brief Serves allocations from a preallocated memory region.
    @note
        A region is one block of the upstream's: the arena's record of the region at its head, then the region's
        bytes, as many as its size names.
    @see MemoryResource
*/
class PMAAPI_TYPE ArenaMemoryResource : public MemoryResource {
public:
    /**
        @brief Constructor
        @param initialSize
            The size of the first allocated region from which allocation requests are served.
        @param regionSize
            When a memory region backing allocation requests has not enough free space to serve an
            allocation, an additional region is allocated for both the current and all subsequent allocations.
            This parameter denotes the size of these additionally allocated regions.
        @param growthFactor
            It describes by which factor should each subsequently allocated region be scaled,
            relative to the previous region. A list of possible region allocation would look like:

            regions = {initialSize, regionSize, regions[1] * growthFactor, regions[2] * growthFactor, ... , regions[n - 1] *
       growthFactor}

        @param upstream
            The backing memory region will be allocated using the given upstream MemoryResource.
    */
    PMAAPI_MEMBER ArenaMemoryResource(std::size_t initialSize,
                                      std::size_t regionSize,
                                      float growthFactor,
                                      MemoryResource* upstream);
    /**
        @brief Constructor
        @param regionSize
            When a memory region backing allocation requests has not enough free space to serve an
            allocation, an additional region is allocated for both the current and all subsequent allocations.
            This parameter denotes the size of the initial and all subsequently allocated regions.
        @param growthFactor
            It describes by which factor should each subsequently allocated region be scaled,
            relative to the previous region. A list of possible region allocation would look like:

            regions = {regionSize, regionSize, regions[1] * growthFactor, regions[2] * growthFactor, ... , regions[n - 1] *
       growthFactor}

        @param upstream
            The backing memory region will be allocated using the given upstream MemoryResource.
    */
    PMAAPI_MEMBER ArenaMemoryResource(std::size_t regionSize, float growthFactor, MemoryResource* upstream);
    /**
        @brief Constructor
        @param regionSize
            When a memory region backing allocation requests has not enough free space to serve an
            allocation, an additional region is allocated for both the current and all subsequent allocations.
            This parameter denotes the size of the initial and all subsequently allocated regions.
        @note
            The growth factor in this case will be 1.0, i.e. no growth.
        @param upstream
            The backing memory region will be allocated using the given upstream MemoryResource.
    */
    PMAAPI_MEMBER ArenaMemoryResource(std::size_t regionSize, MemoryResource* upstream);

    PMAAPI_MEMBER ~ArenaMemoryResource();

    ArenaMemoryResource(const ArenaMemoryResource&) = delete;
    ArenaMemoryResource& operator=(const ArenaMemoryResource&) = delete;

    PMAAPI_MEMBER ArenaMemoryResource(ArenaMemoryResource&&);
    PMAAPI_MEMBER ArenaMemoryResource& operator=(ArenaMemoryResource&&);

    /**
        @brief Allocates from the currently active memory region, or from the next region of the growth
            sequence where the active one has not enough free space.
        @note
            A request that the next region of the growth sequence cannot hold with the padding its alignment may need
            is given a region of its own, sized to hold it, which leaves the active region and the growth sequence
            as they were.
        @return
            nullptr, with the arena as it was, when the upstream refuses a region, or gives a block less aligned
            than asked that cannot hold the arena's record at its head or the request, which is handed back; and, with
            nothing asked of the upstream, when the alignment is zero or not a power of two, or when the region the
            request needs would be larger than PTRDIFF_MAX.
    */
    PMAAPI_MEMBER void* allocate(std::size_t size, std::size_t alignment) override;
    /**
        @brief This is a no-op, and the regions are only freed when the arena itself is destroyed.
    */
    PMAAPI_MEMBER void deallocate(void* ptr, std::size_t size, std::size_t alignment) override;
    /**
        @brief The upstream memory resource was passed through the constructor and is backing all arena allocations.
    */
    PMAAPI_MEMBER MemoryResource* getUpstreamMemoryResource() const;

private:
    class Impl;
    ScopedPtr<Impl, FactoryDestroy<Impl>> pImpl;
};

}  // namespace pma
