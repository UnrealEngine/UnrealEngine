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

namespace FGaussianSplatShared
{
	static const unsigned int EFloat_PositionOffset			= 0u;
	static const unsigned int EFloat_ScaleOffset			= 12u;
	static const unsigned int EFloat_RotationOffset			= 24u;
	static const unsigned int EFloat_ColorOpacityOffset		= 40u;
	static const unsigned int EFloat_Stride					= 56u;

	static const unsigned int EQuantized_PositionOffset		= 0u;
	static const unsigned int EQuantized_ScaleOffset		= 8u;
	static const unsigned int EQuantized_RotationOffset		= 12u;
	static const unsigned int EQuantized_ColorOpacityOffset	= 16u;
	static const unsigned int EQuantized_Stride				= 20u;

#ifdef GPU_SIMULATION
	float3 Unpack_10_10_10(uint Packed, float3 Scale, float3 Bias)
	{
		const uint Mask10 = (1 << 10) - 1;
		const float3 Unpacked = float3(float(Packed >> 20), float((Packed >> 10) & Mask10), float(Packed & Mask10));
		return (Unpacked * Scale) + Bias;
	}

	float3 Unpack_21_21_21(uint2 Packed, float3 Scale, float3 Bias)
	{
		const uint Mask21 = (1 << 21) - 1;
		const uint Z = Packed.x & Mask21;
		const uint Y = ((Packed.x >> 21) | (Packed.y << 11)) & Mask21;
		const uint X = (Packed.y >> 10) & Mask21;
		const float3 Unpacked = float3(float(X), float(Y), float(Z));
		return (Unpacked * Scale) + Bias;
	}

	float3 Unpack_11_11_10_Exp(uint Packed, float3 Scale, float3 Bias)
	{
		const uint Mask11 = (1 << 11) - 1;
		const uint Mask10 = (1 << 10) - 1;
		const float3 Unpacked = float3(float(Packed >> 21), float((Packed >> 10) & Mask11), float(Packed & Mask10));
		return exp((Unpacked * Scale) + Bias);
	}

	float4 Unpack_8_8_8_8(uint Packed, float4 Scale, float4 Bias)
	{
		const float4 Unpacked = float4(float(Packed >> 24), float((Packed >> 16) & 0xff), float((Packed >> 8) & 0xff), float(Packed & 0xff));
		return (Unpacked * Scale) + Bias;
	}

	float4 UnpackQuat(uint Packed)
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
	inline FVector3f Unpack_10_10_10(uint32 Packed, const FVector3f& Scale, const FVector3f& Bias)
	{
		const uint32 Mask10 = (1 << 10) - 1;
		const FVector3f Unpacked = FVector3f(float(Packed >> 20), float((Packed >> 10) & Mask10), float(Packed & Mask10));
		return (Unpacked * Scale) + Bias;
	}

	inline FVector3f Unpack_21_21_21(uint32 Packed0, uint32 Packed1, const FVector3f& Scale, const FVector3f& Bias)
	{
		constexpr uint32 Mask21 = (1 << 21) - 1;
		const uint32 QZ = Packed0 & Mask21;
		const uint32 QY = ((Packed0 >> 21) | (Packed1 << 11)) & Mask21;
		const uint32 QX = (Packed1 >> 10) & Mask21;
		const FVector3f Unpacked = FVector3f(float(QX), float(QY), float(QZ));
		return (Unpacked * Scale) + Bias;
	}

	inline FVector3f Unpack_11_11_10_Exp(uint32 Packed, const FVector3f& Scale, const FVector3f& Bias)
	{
		constexpr uint32 Mask11 = (1 << 11) - 1;
		constexpr uint32 Mask10 = (1 << 10) - 1;
		const FVector3f Unpacked = FVector3f(float(Packed >> 21), float((Packed >> 10) & Mask11), float(Packed & Mask10));
		const FVector3f LogScale = (Unpacked * Scale) + Bias;
		return FVector3f(FMath::Exp(LogScale.X), FMath::Exp(LogScale.Y), FMath::Exp(LogScale.Z));
	}

	inline FVector4f Unpack_8_8_8_8(uint32 Packed, const FVector4f& Scale, const FVector4f& Bias)
	{
		const FVector4f Unpacked = FVector4f(float(Packed >> 24), float((Packed >> 16) & 0xff), float((Packed >> 8) & 0xff), float(Packed & 0xff));
		return (Unpacked * Scale) + Bias;
	}

	inline FQuat4f UnpackQuat(uint32 Packed)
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
}

