// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDG.h"

namespace UE::IREE::HAL::RDG
{

iree_status_t BufferCreate(iree_allocator_t HostAllocator, iree_hal_allocator_t* DeviceAllocator, const iree_hal_buffer_params_t* Params, iree_device_size_t AllocationSize, iree_hal_buffer_t** OutBuffer);

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG