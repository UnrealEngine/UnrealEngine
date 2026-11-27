// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/Matrix.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "MeshPaintCore.h"

/**
 * Brush falloff and blend math shared by every paint backend.
 * The falloff and blend functions only use float scalars so a shader can mirror them line for line.
 */
namespace UE::MeshPaintingCore
{
	/** Falloff shape of a brush, in world units. The brush is a cylinder along the dab normal. */
	struct FBrushFalloff
	{
		float Radius = 0.0f;
		/** Distance from the axis below which paint is at full strength. */
		float InnerRadius = 0.0f;
		/** Half height of the cylinder. */
		float Depth = 0.0f;
		/** Distance from the dab plane below which paint is at full strength. */
		float InnerDepth = 0.0f;
		float Strength = 0.0f;
	};

	/** Everything needed to evaluate one dab at a world position. */
	struct FBrushFrame
	{
		/** Maps world space to a space where the dab is at the origin and its normal is +Z. */
		FMatrix WorldToBrush = FMatrix::Identity;
		FVector Location = FVector::ZeroVector;
		FVector Normal = FVector::UpVector;
		FLinearColor Color = FLinearColor::White;
		FBrushFalloff Falloff;
	};

	inline FBrushFalloff MakeBrushFalloff(FMeshPaintBrush const& InBrush)
	{
		const float FalloffFraction = FMath::Clamp(InBrush.Falloff, 0.0f, 1.0f);

		FBrushFalloff Falloff;
		Falloff.Radius = FMath::Max(InBrush.Radius, 0.01f);
		Falloff.InnerRadius = Falloff.Radius * (1.0f - FalloffFraction);
		Falloff.Depth = Falloff.Radius;
		Falloff.InnerDepth = Falloff.Depth * (1.0f - FalloffFraction);
		Falloff.Strength = FMath::Clamp(InBrush.Strength, 0.0f, 1.0f);
		return Falloff;
	}

	inline FBrushFrame MakeBrushFrame(FMeshPaintBrush const& InBrush, FMeshPaintDab const& InDab)
	{
		FBrushFrame Frame;
		Frame.Normal = InDab.Normal.GetSafeNormal();
		if (Frame.Normal.IsNearlyZero())
		{
			Frame.Normal = FVector::UpVector;
		}

		FVector AxisX;
		FVector AxisY;
		Frame.Normal.FindBestAxisVectors(AxisX, AxisY);
		Frame.Location = InDab.Location;
		Frame.WorldToBrush = FMatrix(AxisX, AxisY, Frame.Normal, InDab.Location).Inverse();
		Frame.Color = InDab.bErase ? InBrush.EraseColor : InBrush.PaintColor;
		Frame.Falloff = MakeBrushFalloff(InBrush);
		return Frame;
	}

	/** Radius of the sphere that bounds the brush cylinder. */
	inline double GetBrushBoundsRadius(FBrushFalloff const& InFalloff)
	{
		return (double)InFalloff.Radius * UE_DOUBLE_SQRT_2;
	}

	inline double GetBrushBoundsRadius(FBrushFrame const& InFrame)
	{
		return GetBrushBoundsRadius(InFrame.Falloff);
	}

	/**
	 * Returns the amount of paint, from 0 to the brush strength, at a point given by its distance from the brush axis
	 * and its distance from the dab plane. Linear falloff between the inner and outer limits, 0 outside the brush.
	 */
	inline float ComputeBrushFalloff(FBrushFalloff const& InFalloff, const float InRadialDistance, const float InDepth)
	{
		if (InRadialDistance > InFalloff.Radius || InDepth > InFalloff.Depth)
		{
			return 0.0f;
		}

		float Amount = 1.0f;
		const float RadialRange = InFalloff.Radius - InFalloff.InnerRadius;
		if (InRadialDistance > InFalloff.InnerRadius && RadialRange > 0.0f)
		{
			Amount *= 1.0f - (InRadialDistance - InFalloff.InnerRadius) / RadialRange;
		}
		const float DepthRange = InFalloff.Depth - InFalloff.InnerDepth;
		if (InDepth > InFalloff.InnerDepth && DepthRange > 0.0f)
		{
			Amount *= 1.0f - (InDepth - InFalloff.InnerDepth) / DepthRange;
		}

		return FMath::Max(Amount, 0.0f) * InFalloff.Strength;
	}

	/** Returns the amount of paint at a world position, 0 outside the brush. */
	inline float ComputePaintAmount(FBrushFrame const& InFrame, FVector const& InWorldPosition)
	{
		const FVector BrushSpacePosition = InFrame.WorldToBrush.TransformPosition(InWorldPosition);
		const float RadialDistance = (float)FMath::Sqrt(FMath::Square(BrushSpacePosition.X) + FMath::Square(BrushSpacePosition.Y));
		return ComputeBrushFalloff(InFrame.Falloff, RadialDistance, (float)FMath::Abs(BrushSpacePosition.Z));
	}

	/** Moves a channel toward the target by at most the paint amount. This is the vertex color blend. */
	inline float BlendStepToward(const float InValue, const float InTarget, const float InAmount)
	{
		const float NewValue = (InValue < InTarget) ? FMath::Min(InTarget, InValue + InAmount) : FMath::Max(InTarget, InValue - InAmount);
		return FMath::Clamp(NewValue, 0.0f, 1.0f);
	}

	/** Interpolates a channel toward the target by an amount. Textures blend this way, see ComposeStrokeResult. */
	inline float BlendLerp(const float InValue, const float InTarget, const float InAmount)
	{
		return InValue + (InTarget - InValue) * InAmount;
	}

	/** Paint of one stroke at one texel, before it is merged into the texture. */
	struct FStrokeLayerTexel
	{
		/** Color of the stroke at the texel. */
		FLinearColor Color = FLinearColor::Transparent;
		/** Highest coverage of the dabs that reached the texel, from 0 to the brush opacity. */
		float Mask = 0.0f;
	};

	/**
	 * Adds a dab to the stroke layer of a texel. The mask only rises to the coverage of the dab, so the dabs of a stroke
	 * never add up beyond the brush opacity, and the layer color moves toward the dab color by the share of the rise.
	 * @param InCoverage	ComputeBrushFalloff of the dab at the texel: its falloff shape times the brush opacity.
	 */
	inline void AccumulateStrokeLayer(FLinearColor const& InDabColor, const float InCoverage, FStrokeLayerTexel& InOutLayer)
	{
		const float Rise = FMath::Max(InCoverage - InOutLayer.Mask, 0.0f);
		const float NewMask = InOutLayer.Mask + Rise;
		if (NewMask > 0.0f)
		{
			InOutLayer.Color = FMath::Lerp(InOutLayer.Color, InDabColor, Rise / NewMask);
		}
		InOutLayer.Mask = NewMask;
	}

	/** Returns a texel after the stroke: its value at the start of the stroke moved toward the layer color by the mask, on the channels the brush writes. */
	inline FLinearColor ComposeStrokeResult(FMeshPaintBrush const& InBrush, FLinearColor const& InStart, FStrokeLayerTexel const& InLayer)
	{
		FLinearColor Result = InStart;
		if (InBrush.bWriteRed)
		{
			Result.R = BlendLerp(InStart.R, InLayer.Color.R, InLayer.Mask);
		}
		if (InBrush.bWriteGreen)
		{
			Result.G = BlendLerp(InStart.G, InLayer.Color.G, InLayer.Mask);
		}
		if (InBrush.bWriteBlue)
		{
			Result.B = BlendLerp(InStart.B, InLayer.Color.B, InLayer.Mask);
		}
		if (InBrush.bWriteAlpha)
		{
			Result.A = BlendLerp(InStart.A, InLayer.Color.A, InLayer.Mask);
		}
		return Result;
	}

	/** Applies BlendStepToward to the channels the brush writes. */
	inline void BlendVertexColor(FMeshPaintBrush const& InBrush, FLinearColor const& InBrushColor, const float InAmount, FLinearColor& InOutColor)
	{
		if (InBrush.bWriteRed)
		{
			InOutColor.R = BlendStepToward(InOutColor.R, InBrushColor.R, InAmount);
		}
		if (InBrush.bWriteGreen)
		{
			InOutColor.G = BlendStepToward(InOutColor.G, InBrushColor.G, InAmount);
		}
		if (InBrush.bWriteBlue)
		{
			InOutColor.B = BlendStepToward(InOutColor.B, InBrushColor.B, InAmount);
		}
		if (InBrush.bWriteAlpha)
		{
			InOutColor.A = BlendStepToward(InOutColor.A, InBrushColor.A, InAmount);
		}
	}
}
