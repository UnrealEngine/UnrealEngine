// Copyright Epic Games, Inc. All Rights Reserved.

#include <ts/model_data_provider_interface.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

Model_Data::allocations_t Model_Data::_allocated;
Model_Data::cached_allocations_t Model_Data::_allocated_cached;
size_t Model_Data::_cached_allocation_size = 0;

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
