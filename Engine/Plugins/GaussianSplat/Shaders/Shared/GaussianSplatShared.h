// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#define COORDINATE_SPACE_LH_FRU 0
#define COORDINATE_SPACE_RH_RUB 1
#define COORDINATE_SPACE_RH_RDF 2

namespace FGaussianSplatSHConstants
{
	static const float SH_C0 = 0.28209479177387814f;
	static const float SH_C1 = 0.4886025119029199f;

	static const float SH_C2_0 = 1.0925484305920792f;
	static const float SH_C2_1 = -1.0925484305920792f;
	static const float SH_C2_2 = 0.31539156525252005f;
	static const float SH_C2_3 = -1.0925484305920792f;
	static const float SH_C2_4 = 0.5462742152960396f;
	static const float SH_C3_0 = -0.5900435899266435f;

	static const float SH_C3_1 = 2.890611442640554f;
	static const float SH_C3_2 = -0.4570457994644658f;
	static const float SH_C3_3 = 0.3731763325901154f;
	static const float SH_C3_4 = -0.4570457994644658f;
	static const float SH_C3_5 = 1.445305721320277f;
	static const float SH_C3_6 = -0.5900435899266435f;
}

struct FGaussianSplatShared
{
	enum
	{
		EFloat_PositionOffset			= 0u,
		EFloat_ScaleOffset				= 12u,
		EFloat_RotationOffset			= 24u,
		EFloat_ColorOpacityOffset		= 40u,
		EFloat_Stride					= 56u,

		EQuantized_PositionOffset		= 0u,
		EQuantized_ScaleOffset			= 4u,
		EQuantized_RotationOffset		= 8u,
		EQuantized_ColorOpacityOffset	= 12u,
		EQuantized_Stride				= 16u,
	};

#ifdef GPU_SIMULATION
	static float3 Unpack_10_10_10(uint Packed, float3 Scale, float3 Bias)
	{
		const uint Mask10 = (1 << 10) - 1;
		const float3 Unpacked = float3(float(Packed >> 20), float((Packed >> 10) & Mask10), float(Packed & Mask10));
		return (Unpacked * Scale) + Bias;
	}

	static float4 Unpack_8_8_8_8(uint Packed, float4 Scale, float4 Bias)
	{
		const float4 Unpacked = float4(float(Packed >> 24), float((Packed >> 16) & 0xff), float((Packed >> 8) & 0xff), float(Packed & 0xff));
		return (Unpacked * Scale) + Bias;
	}

	static float4 UnpackQuat(uint Packed)
	{
		const uint Mask11 = (1 << 11) - 1;
		const uint Mask10 = (1 << 10) - 1;

		float4 Unpacked;
		Unpacked.x = (float( Packed >> 21)           * 2.0f / 2047.0f) - 1.0f;
		Unpacked.y = (float((Packed >> 10) & Mask11) * 2.0f / 2047.0f) - 1.0f;
		Unpacked.z = (float((Packed >>  0) & Mask10) * 2.0f / 1023.0f) - 1.0f;
		Unpacked.w = sqrt(max(1.0f - dot(Unpacked.xyz, Unpacked.xyz), 0.0f));
		return Unpacked;
	}
#else
	static FVector3f Unpack_10_10_10(uint32 Packed, const FVector3f& Scale, const FVector3f& Bias)
	{
		const uint32 Mask10 = (1 << 10) - 1;
		const FVector3f Unpacked = FVector3f(float(Packed >> 20), float((Packed >> 10) & Mask10), float(Packed & Mask10));
		return (Unpacked * Scale) + Bias;
	}

	static FVector4f Unpack_8_8_8_8(uint32 Packed, const FVector4f& Scale, const FVector4f& Bias)
	{
		const FVector4f Unpacked = FVector4f(float(Packed >> 24), float((Packed >> 16) & 0xff), float((Packed >> 8) & 0xff), float(Packed & 0xff));
		return (Unpacked * Scale) + Bias;
	}

	static FQuat4f UnpackQuat(uint32 Packed)
	{
		constexpr uint32 Mask11 = (1 << 11) - 1;
		constexpr uint32 Mask10 = (1 << 10) - 1;

		FQuat4f Unpacked;
		Unpacked.X = (float( Packed >> 21)			 * 2.0f / 2047.0f) - 1.0f;
		Unpacked.Y = (float((Packed >> 10) & Mask11) * 2.0f / 2047.0f) - 1.0f;
		Unpacked.Z = (float((Packed >>  0) & Mask10) * 2.0f / 1023.0f) - 1.0f;
		Unpacked.W = FMath::Sqrt(FMath::Max(1.0f - (Unpacked.X * Unpacked.X) - (Unpacked.Y * Unpacked.Y) - (Unpacked.Z * Unpacked.Z), 0.0f));
		return Unpacked;
	}
#endif
};
