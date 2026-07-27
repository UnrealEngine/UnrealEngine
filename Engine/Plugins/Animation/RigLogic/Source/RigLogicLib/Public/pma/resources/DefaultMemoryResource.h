// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "pma/Defs.h"
#include "pma/MemoryResource.h"

#include <cstddef>

namespace pma {

/**
    @brief A MemoryResource that delegates to malloc / free.
    @see MemoryResource
*/
class DefaultMemoryResource : public MemoryResource {
public:
    PMAAPI void* allocate(std::size_t size, std::size_t alignment) override;
    PMAAPI void deallocate(void* ptr, std::size_t size, std::size_t alignment) override;
};

}  // namespace pma
