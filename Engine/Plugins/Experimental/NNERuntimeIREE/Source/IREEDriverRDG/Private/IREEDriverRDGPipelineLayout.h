// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#ifdef WITH_IREE_DRIVER_RDG

#include "IREEDriverRDG.h"

namespace UE::IREE::HAL::RDG
{

iree_status_t PipelineLayoutCreate(iree_allocator_t HostAllocator, iree_hal_pipeline_layout_t** OutPipelineLayout);

} // UE::IREE

#endif // WITH_IREE_DRIVER_RDG