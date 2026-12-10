// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/Matrix.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "MeshPaintBrushAlpha.h"
#include "MeshPaintCore.h"
#include "Templates/SharedPointer.h"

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
		/** Replaces the round falloff when set. */
		TSharedPtr<const FMeshPaintBrushAlpha> Alpha;
		/** Mip the alpha is sampled at. */
		float AlphaMip = 0.0f;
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

	/**
	 * In plane axes of a dab. AxisY is the top of the brush alpha, AxisX its right as seen from outside the surface.
	 * @param InNormal			Unit dab normal.
	 * @param InTangent			Direction of AxisY before the rotation. Zero, or along the normal, picks axes from the normal alone.
	 * @param InAngleDegrees	Rotation around the normal. A positive angle turns AxisY toward AxisX.
	 */
	inline void MakeBrushAxes(FVector const& InNormal, FVector const& InTangent, const float InAngleDegrees, FVector& OutAxisX, FVector& OutAxisY)
	{
		const FVector ProjectedTangent = InTangent - InNormal * (InTangent | InNormal);
		const double TangentLength = InTangent.Size();
		const double ProjectedLength = ProjectedTangent.Size();
		// Written so that a NaN tangent falls back too.
		if (TangentLength > 0.0 && ProjectedLength >= 1.e-4 * TangentLength)
		{
			OutAxisY = ProjectedTangent / ProjectedLength;
			OutAxisX = FVector::CrossProduct(InNormal, OutAxisY);
		}
		else
		{
			InNormal.FindBestAxisVectors(OutAxisX, OutAxisY);
		}

		// No rotation math at all at angle 0, so that a dab without tangent or angle keeps the axes bit for bit.
		if (InAngleDegrees == 0.0f || !FMath::IsFinite(InAngleDegrees))
		{
			return;
		}

		double Sin = 0.0;
		double Cos = 1.0;
		FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians((double)InAngleDegrees));
		const FVector AxisX = OutAxisX;
		const FVector AxisY = OutAxisY;
		OutAxisX = AxisX * Cos - AxisY * Sin;
		OutAxisY = AxisY * Cos + AxisX * Sin;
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
		MakeBrushAxes(Frame.Normal, InDab.Tangent, InBrush.AlphaAngle, AxisX, AxisY);
		Frame.Location = InDab.Location;
		Frame.WorldToBrush = FMatrix(AxisX, AxisY, Frame.Normal, InDab.Location).Inverse();
		Frame.Color = InDab.bErase ? InBrush.EraseColor : InBrush.PaintColor;
		Frame.Falloff = MakeBrushFalloff(InBrush);
		return Frame;
	}

	/** Cosine a unit surface normal dotted with the dab normal must exceed. Below -1 when nothing is culled. */
	inline float GetBackfaceCosine(FMeshPaintBrush const& InBrush)
	{
		// Written so that a NaN angle culls nothing.
		if (!InBrush.bOnlyFrontFacing || !(InBrush.BackfaceAngle < 180.0f))
		{
			return -2.0f;
		}

		// The cosine of 90 degrees is not exactly 0 in floats, and 90 must keep exactly the plain front face test.
		const float Cosine = FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(InBrush.BackfaceAngle, 1.0f, 180.0f)));
		return (FMath::Abs(Cosine) < 1.e-6f) ? 0.0f : Cosine;
	}

	inline bool IsFacingBrush(const float InNormalDot, const float InBackfaceCosine)
	{
		return InNormalDot > InBackfaceCosine;
	}

	/** Radius of the sphere that bounds the brush: the cylinder of the round brush, or the box of side 2 * Radius of an alpha. */
	inline double GetBrushBoundsRadius(FBrushFalloff const& InFalloff, const bool bInHasAlpha)
	{
		return (double)InFalloff.Radius * (bInHasAlpha ? UE_DOUBLE_SQRT_3 : UE_DOUBLE_SQRT_2);
	}

	/** Bounds of the round brush. */
	inline double GetBrushBoundsRadius(FBrushFalloff const& InFalloff)
	{
		return GetBrushBoundsRadius(InFalloff, false);
	}

	inline double GetBrushBoundsRadius(FBrushFrame const& InFrame)
	{
		return GetBrushBoundsRadius(InFrame.Falloff, InFrame.Alpha.IsValid());
	}

	/** World size of a texel of a mesh, from its surface area, the area its triangles cover in UV space (0..1) and the texture size. 0 when unknown. */
	inline float ComputeTexelWorldSize(const double InSurfaceArea, const double InUVArea, FIntPoint const& InTextureSize)
	{
		const double NumTexels = (double)InTextureSize.X * (double)InTextureSize.Y;
		// Written so that NaN areas give 0 too.
		if (!(InSurfaceArea > 0.0) || !(InUVArea > 0.0) || !(NumTexels > 0.0))
		{
			return 0.0f;
		}
		return (float)FMath::Sqrt(InSurfaceArea / (InUVArea * NumTexels));
	}

	/** How much a transform scales lengths on average, the cube root of its absolute determinant. */
	inline double GetAverageScale(FMatrix const& InTransform)
	{
		return FMath::Pow(FMath::Abs(InTransform.Determinant()), 1.0 / 3.0);
	}

	/**
	 * Mip of a brush alpha whose texels are about the size of the target texels, so the alpha doesn't alias.
	 * @param InAlphaSize		Largest side of mip 0 of the alpha.
	 * @param InTexelWorldSize	World size of a texel of the painted texture.
	 */
	inline float ComputeBrushAlphaMip(const float InRadius, const int32 InAlphaSize, const float InTexelWorldSize)
	{
		if (!(InRadius > 0.0f))
		{
			return 0.0f;
		}
		const float AlphaTexelsPerTargetTexel = InTexelWorldSize * (float)InAlphaSize / (2.0f * InRadius);
		// Written so that NaN gives mip 0 too.
		if (!(AlphaTexelsPerTargetTexel > 1.0f))
		{
			return 0.0f;
		}
		return FMath::Log2(AlphaTexelsPerTargetTexel);
	}

	/** Returns the depth factor of the falloff, from 0 to 1, at a distance from the dab plane. Strength is not applied. */
	inline float ComputeBrushDepthFalloff(FBrushFalloff const& InFalloff, const float InDepth)
	{
		if (InDepth > InFalloff.Depth)
		{
			return 0.0f;
		}

		const float DepthRange = InFalloff.Depth - InFalloff.InnerDepth;
		if (InDepth > InFalloff.InnerDepth && DepthRange > 0.0f)
		{
			return 1.0f - (InDepth - InFalloff.InnerDepth) / DepthRange;
		}
		return 1.0f;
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
		// The depth factor is exactly 1 where the old code skipped the multiply, so the results are unchanged bit for bit.
		Amount *= ComputeBrushDepthFalloff(InFalloff, InDepth);

		return FMath::Max(Amount, 0.0f) * InFalloff.Strength;
	}

	/**
	 * Returns the amount of paint of a brush with an alpha at a brush space position: the alpha over the square of side
	 * 2 * Radius, times the depth falloff and the strength. AxisY of the brush is the top of the alpha.
	 */
	inline float ComputeBrushAlphaCoverage(FBrushFalloff const& InFalloff, FMeshPaintBrushAlpha const& InAlpha, const float InAlphaMip, FVector const& InBrushSpacePosition)
	{
		const float X = (float)InBrushSpacePosition.X;
		const float Y = (float)InBrushSpacePosition.Y;
		const float Depth = (float)FMath::Abs(InBrushSpacePosition.Z);
		if (FMath::Abs(X) > InFalloff.Radius || FMath::Abs(Y) > InFalloff.Radius || Depth > InFalloff.Depth)
		{
			return 0.0f;
		}

		const FVector2f UV(X / InFalloff.Radius * 0.5f + 0.5f, 0.5f - Y / InFalloff.Radius * 0.5f);
		return InAlpha.Sample(UV, InAlphaMip) * ComputeBrushDepthFalloff(InFalloff, Depth) * InFalloff.Strength;
	}

	/** Returns the amount of paint at a world position, 0 outside the brush. */
	inline float ComputePaintAmount(FBrushFrame const& InFrame, FVector const& InWorldPosition)
	{
		const FVector BrushSpacePosition = InFrame.WorldToBrush.TransformPosition(InWorldPosition);
		if (InFrame.Alpha.IsValid())
		{
			return ComputeBrushAlphaCoverage(InFrame.Falloff, *InFrame.Alpha, InFrame.AlphaMip, BrushSpacePosition);
		}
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
	 * Adds a dab to the stroke layer of a texel. The mask only rises toward the coverage of the dab, so the dabs of a stroke
	 * never add up beyond the brush opacity, and the layer color moves toward the dab color by the share of the rise.
	 * @param InCoverage	ComputeBrushFalloff of the dab at the texel: its falloff shape times the brush opacity.
	 * @param InFlow		Share of the way to the coverage the mask rises, clamped to 0 to 1. At 1 the mask reaches the coverage.
	 */
	inline void AccumulateStrokeLayer(FLinearColor const& InDabColor, const float InCoverage, const float InFlow, FStrokeLayerTexel& InOutLayer)
	{
		const float Rise = FMath::Max(InCoverage - InOutLayer.Mask, 0.0f) * FMath::Clamp(InFlow, 0.0f, 1.0f);
		const float NewMask = InOutLayer.Mask + Rise;
		if (NewMask > 0.0f)
		{
			InOutLayer.Color = FMath::Lerp(InOutLayer.Color, InDabColor, Rise / NewMask);
		}
		InOutLayer.Mask = NewMask;
	}

	/** AccumulateStrokeLayer at a flow of 1. */
	inline void AccumulateStrokeLayer(FLinearColor const& InDabColor, const float InCoverage, FStrokeLayerTexel& InOutLayer)
	{
		AccumulateStrokeLayer(InDabColor, InCoverage, 1.0f, InOutLayer);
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
