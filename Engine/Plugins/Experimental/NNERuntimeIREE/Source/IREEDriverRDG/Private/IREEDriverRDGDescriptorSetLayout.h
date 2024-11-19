// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDG.h"

namespace UE::IREE::HAL::RDG
{

iree_status_t DescriptorSetLayoutCreate(iree_allocator_t HostAllocator, iree_hal_descriptor_set_layout_t** OutDescriptorSetLayout);

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG