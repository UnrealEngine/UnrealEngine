// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Metadata/PCGMetadataCommon.h"

#include "ComputeFramework/ShaderParamTypeDefinition.h"

#if WITH_EDITOR
/** Maps EPCGMetadataTypes to HLSL type info for GPU override codegen. */
struct FPCGKernelOverridableParamTypeInfo
{
	/** HLSL type name (e.g. "uint", "float3", "float4x4"). */
	const TCHAR* HLSLType = nullptr;

	/** Suffix for the GetFirstAttributeAs*() HLSL accessor (e.g. "Uint", "Float3", "Transform"). */
	const TCHAR* AccessorSuffix = nullptr;

	/** Shader fundamental type (Float, Uint, Int, etc.). */
	EShaderFundamentalType FundamentalType = EShaderFundamentalType::None;

	/** Number of rows. */
	int32 NumRows = 0;

	/** Number of columns. */
	int32 NumCols = 0;

	/** Returns the appropriate FShaderValueType, selecting the correct scalar/vector/matrix overload. */
	FShaderValueTypeHandle GetShaderValueType() const;

	static const FPCGKernelOverridableParamTypeInfo& Get(EPCGMetadataTypes InType);
};
#endif
