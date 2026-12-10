// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintGpuShaders.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "RHIDefinitions.h"

namespace UE::MeshPaintingGpu
{
	bool ShouldCompilePaintShader(const EShaderPlatform InPlatform)
	{
		return IsPCPlatform(InPlatform) && IsFeatureLevelSupported(InPlatform, ERHIFeatureLevel::SM5);
	}

	IMPLEMENT_GLOBAL_SHADER(FMeshPaintDabBatchCS, "/Plugin/MeshPainting/Private/MeshPaintDabBatch.usf", "MainCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FMeshPaintTileCullCS, "/Plugin/MeshPainting/Private/MeshPaintTileCull.usf", "MainCS", SF_Compute);
}
