// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "pma/Defs.h"
#include "pma/MemoryResource.h"

#include <cstddef>

namespace pma {

/**
    @brief A MemoryResource that honors alignment requirements.
    @see MemoryResource
*/
class PMAAPI_TYPE AlignedMemoryResource : public MemoryResource {
public:
    /**
        @brief Returns a block of size bytes aligned to alignment, or nullptr.
        @note
            nullptr for an alignment that is not a power of two (0 included), for a size the platform allocator cannot
            satisfy and for a size above SIZE_MAX less the alignment and a pointer's size. A size of 0 is allocated as
            1, so it too hands out an aligned block on every platform.
    */
    PMAAPI_MEMBER void* allocate(std::size_t size, std::size_t alignment) override;
    /**
        @brief Releases a block allocate handed out; nullptr is ignored, size and alignment are not read.
    */
    PMAAPI_MEMBER void deallocate(void* ptr, std::size_t size, std::size_t alignment) override;
};

}  // namespace pma
