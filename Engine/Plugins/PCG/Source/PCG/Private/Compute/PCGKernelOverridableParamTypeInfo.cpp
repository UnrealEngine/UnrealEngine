// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PCGKernelOverridableParamTypeInfo.h"

#if WITH_EDITOR
FShaderValueTypeHandle FPCGKernelOverridableParamTypeInfo::GetShaderValueType() const
{
	check(NumRows >= 1 && NumRows <= 4 && NumCols >= 1 && NumCols <= 4);

	if (NumCols > 1)
	{
		return FShaderValueType::Get(FundamentalType, NumRows, NumCols);
	}
	else if (NumRows > 1)
	{
		return FShaderValueType::Get(FundamentalType, NumRows);
	}
	else
	{
		return FShaderValueType::Get(FundamentalType);
	}
}

const FPCGKernelOverridableParamTypeInfo& FPCGKernelOverridableParamTypeInfo::Get(EPCGMetadataTypes InType)
{
	static const FPCGKernelOverridableParamTypeInfo BoolInfo      = { TEXT("bool"),     TEXT("Bool"),      EShaderFundamentalType::Bool,  1, 1 };
	static const FPCGKernelOverridableParamTypeInfo UintInfo      = { TEXT("uint"),     TEXT("Uint"),      EShaderFundamentalType::Uint,  1, 1 };
	static const FPCGKernelOverridableParamTypeInfo IntInfo       = { TEXT("int"),      TEXT("Int"),       EShaderFundamentalType::Int,   1, 1 };
	static const FPCGKernelOverridableParamTypeInfo FloatInfo     = { TEXT("float"),    TEXT("Float"),     EShaderFundamentalType::Float, 1, 1 };
	static const FPCGKernelOverridableParamTypeInfo Float2Info    = { TEXT("float2"),   TEXT("Float2"),    EShaderFundamentalType::Float, 2, 1 };
	static const FPCGKernelOverridableParamTypeInfo Float3Info    = { TEXT("float3"),   TEXT("Float3"),    EShaderFundamentalType::Float, 3, 1 };
	static const FPCGKernelOverridableParamTypeInfo Float4Info    = { TEXT("float4"),   TEXT("Float4"),    EShaderFundamentalType::Float, 4, 1 };
	static const FPCGKernelOverridableParamTypeInfo RotatorInfo   = { TEXT("float3"),   TEXT("Rotator"),   EShaderFundamentalType::Float, 3, 1 };
	static const FPCGKernelOverridableParamTypeInfo QuatInfo      = { TEXT("float4"),   TEXT("Quat"),      EShaderFundamentalType::Float, 4, 1 };
	static const FPCGKernelOverridableParamTypeInfo TransformInfo = { TEXT("float4x4"), TEXT("Transform"), EShaderFundamentalType::Float, 4, 4 };

	switch (InType)
	{
	case EPCGMetadataTypes::Boolean:
		return BoolInfo;
	case EPCGMetadataTypes::Name:
	case EPCGMetadataTypes::Enum:
		return UintInfo;
	case EPCGMetadataTypes::Integer32:
	case EPCGMetadataTypes::Integer64: // Note: truncated to 32-bit in HLSL.
		return IntInfo;
	case EPCGMetadataTypes::Float:
	case EPCGMetadataTypes::Double: // Note: reduced to 32-bit float in HLSL.
		return FloatInfo;
	case EPCGMetadataTypes::Vector2:
		return Float2Info;
	case EPCGMetadataTypes::Vector:
		return Float3Info;
	case EPCGMetadataTypes::Vector4:
		return Float4Info;
	case EPCGMetadataTypes::Rotator:
		return RotatorInfo;
	case EPCGMetadataTypes::Quaternion:
		return QuatInfo;
	case EPCGMetadataTypes::Transform:
		return TransformInfo;
	default:
		ensureMsgf(false, TEXT("Unsupported EPCGMetadataTypes '%s' in GPU override type mapping."), *StaticEnum<EPCGMetadataTypes>()->GetNameStringByValue(static_cast<int64>(InType)));
		return UintInfo;
	}
}
#endif
