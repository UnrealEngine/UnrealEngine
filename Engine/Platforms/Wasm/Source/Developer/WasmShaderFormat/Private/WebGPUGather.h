// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "WebShaderCode.h"

namespace UE::WebGPUShaderFormat
{
	struct FGatherDeclaration
	{
		uint32 Group = 0;
		uint32 Binding = 0;
		FString AddressSpace;
		FString Name;
		FString Type;
	};

	/**
	 * Fits a stage that declares more than Budget storage buffers by reading some read-only arrays through gather heaps:
	 * read-only storage buffers the RHI binds whole, with each gathered array's (heap, word offset, word count) in a
	 * uniform. Candidates are read-only arrays of 32-bit scalars, vectors, or structs of them (typed buffers lowered to
	 * words included), used only through indexed loads, arrayLength or Tint's pointer lets. The heaps take the budget the
	 * gathered arrays free, up to MaxGatherHeaps.
	 * Returns the number of gathered arrays: 0 when the stage is within Budget, -1 when too few arrays qualify or the stage
	 * has no uniform buffer left for the ranges (OutWhy says why, and Wgsl and Table are unchanged).
	 */
	int32 GatherReadOnlyStorageBuffers(FString& Wgsl, TArray<FWebShaderBinding>& Table, TConstArrayView<FGatherDeclaration> Declarations, int32 Budget, FString& OutWhy);

	inline constexpr int32 MaxGatherHeaps = int32(UE::WebShaderCode::MaxGatherHeaps);
	inline constexpr int32 GatherStorageBufferBudget = int32(UE::WebShaderCode::MaxStorageBuffersPerStage);
}
