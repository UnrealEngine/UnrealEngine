// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#ifdef __cplusplus
#include "HLSLTypeAliases.h"

namespace UE::HLSL
{
#endif

struct FMaterialCacheBinData
{
	uint2  PhysicalCoordinate;
	uint   PhysicalBindlessHandle;
	float  InvGamma;
	float4 UVMinAndInvSize;
};

#ifdef __cplusplus
} // namespace UE::HLSL
#endif
