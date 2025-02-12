// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UPCGComputeKernel;
class UPCGCopyPointsSettings;
struct FPCGComputeGraphContext;
struct FPCGContext;

namespace PCGCopyPointsKernel
{
	/** Performs validation common to all copy points kernels. */
	bool IsKernelValid(const UPCGComputeKernel* InKernel, const UPCGCopyPointsSettings* InCopyPointSettings, const FPCGComputeGraphContext* InContext, bool bQuiet);
}
