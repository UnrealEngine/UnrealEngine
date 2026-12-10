// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	GPUBitonicSort.h: Interface for bitonic sorting buffers on the GPU.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "RHI.h"

struct FGPUSortBuffers;

/**
 * Sort a buffer on the GPU using a bitonic merge sort.
 *
 * @param RHICmdList    The command list used to issue dispatches.
 * @param SortBuffers   The buffer to sort including required views and a ping-pong location of appropriate size.
 * @param Count         How many items in the buffer need to be sorted.
 * @param ShaderPlatform  The shader platform used to access the global shader map.
 * @returns The index of the buffer containing sorted results.
 */
ENGINE_API int32 BitonicSortGPUBuffers(
	FRHICommandList& RHICmdList,
	FGPUSortBuffers SortBuffers,
	int32 BufferIndex,
	int32 Count,
	EShaderPlatform ShaderPlatform);

UE_DEPRECATED(5.9, "Use the EShaderPlatform overload instead.")
ENGINE_API int32 BitonicSortGPUBuffers(
	FRHICommandList& RHICmdList,
	FGPUSortBuffers SortBuffers,
	int32 BufferIndex,
	int32 Count,
	ERHIFeatureLevel::Type FeatureLevel);
