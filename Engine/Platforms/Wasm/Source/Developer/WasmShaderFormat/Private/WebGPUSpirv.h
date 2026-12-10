// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::WebGPUShaderFormat
{
	struct FSpirvResourceUse
	{
		bool bSampled = false;
		bool bComparison = false;
		bool bImplicitLod = false;
		bool bFetched = false;
		bool bRead = false;
		bool bWritten = false;
		bool bAtomic = false;
	};

	struct FSpirvImageType
	{
		uint32 Dim = 0;
		uint32 Sampled = 0;
		uint32 Format = 0;
	};

	struct FSpirvModuleInfo
	{
		// Keyed by variable id
		TMap<uint32, FSpirvResourceUse> Uses;
		TMap<uint32, FSpirvImageType> ImageVariables;
		TMap<uint32, TArray<uint32>> Decorations;
		// (texture variable, sampler variable)
		TSet<TPair<uint32, uint32>> TextureSamplerPairs;

		bool HasDecoration(uint32 Id, uint32 Decoration) const
		{
			const TArray<uint32>* Found = Decorations.Find(Id);
			return Found && Found->Contains(Decoration);
		}
	};

	FSpirvModuleInfo ScanSpirv(TConstArrayView<uint32> Spirv);

	// Declares the access of every storage image from its uses (NonReadable when never read, NonWritable when never written)
	void DecorateStorageImageAccess(TArray<uint32>& Spirv, const FSpirvModuleInfo& Info);

	// Removes execution modes WGSL has no equivalent for: early fragment tests, so a fragment shader that writes storage
	// also writes for fragments the depth test rejects
	void RemoveUnsupportedExecutionModes(TArray<uint32>& Spirv);

	// The WGSL texel format token of a SPIR-V image format (empty for Unknown or one WGSL has no name for)
	const ANSICHAR* GetWgslTexelFormat(uint32 SpirvImageFormat);
}
