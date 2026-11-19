// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "RenderGraphResources.h"

namespace UE::HairStrands::Test
{
	/**
	 * Render thread only. Set bRequested: the next voxelization extracts its packed node descs (32 bytes per macro group) and its page indirect args
	 * (FRHIDispatchIndirectParameters: global, then one per macro group), and clears it.
	 */
	struct FVoxelAllocationCapture
	{
		bool bRequested = false;
		uint32 MacroGroupCount = 0;
		TRefCountPtr<FRDGPooledBuffer> NodeDescBuffer;
		TRefCountPtr<FRDGPooledBuffer> IndirectArgsBuffer;
	};
	RENDERER_API extern FVoxelAllocationCapture GVoxelAllocationCapture;
}

#endif // WITH_DEV_AUTOMATION_TESTS
