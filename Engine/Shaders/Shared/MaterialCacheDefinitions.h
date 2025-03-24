// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#ifdef __cplusplus
#include "HLSLTypeAliases.h"

namespace UE::HLSL
{
#endif

struct FMaterialCacheBinData
{
	// DW0
	uint2  PhysicalCoordinate;
	uint   PhysicalBindlessHandle;
	float  InvGamma;
	// DW4
	float4 UVMinAndThreadAdvance;
	// DW8
	uint4 PrimitiveData;
	// DW12
	uint4 Pad16;
};
	
enum class FMaterialCacheFFBlend
{
	/** No blending, overwrite the contents */
	None,
	
	/** This is purely a developmental thing, will be removed */
	Additive
};

#ifdef __cplusplus
} // namespace UE::HLSL
#endif
