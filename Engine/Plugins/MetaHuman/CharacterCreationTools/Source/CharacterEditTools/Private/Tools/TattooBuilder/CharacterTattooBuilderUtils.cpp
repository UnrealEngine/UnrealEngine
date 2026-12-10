// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "RHI.h"
#include "RHIResources.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "TextureResource.h"
#include "VectorTypes.h"

namespace UE::CharacterEditTools::Tattoo::Geometry
{
	using UE::Geometry::Orient;

	double PolygonArea(TConstArrayView<FVector2d> InPolygon)
	{
		if (InPolygon.Num() < 3)
		{
			return 0.0;
		}
		// Fan from the first corner, summed in order (uv_audit.overlaps / surface_stamp._area).
		double Sum = 0.0;
		for (int32 Index = 1; Index + 1 < InPolygon.Num(); ++Index)
		{
			Sum += Orient(InPolygon[0], InPolygon[Index], InPolygon[Index + 1]);
		}
		return FMath::Abs(Sum) / 2.0;
	}

	void ClipConvex(TConstArrayView<FVector2d> InSubject, TConstArrayView<FVector2d> InClip, TArray<FVector2d>& OutPolygon)
	{
		OutPolygon.Reset();
		OutPolygon.Append(InSubject.GetData(), InSubject.Num());
		if (InClip.Num() < 3)
		{
			OutPolygon.Reset();
			return;
		}
		double Winding = 0.0;
		for (int32 Vertex = 0; Vertex < InClip.Num() && Winding == 0.0; ++Vertex)
		{
			Winding = Orient(InClip[Vertex], InClip[(Vertex + 1) % InClip.Num()], InClip[(Vertex + 2) % InClip.Num()]);
		}
		if (Winding == 0.0)
		{
			OutPolygon.Reset();
			return;
		}
		const double Sign = Winding > 0.0 ? 1.0 : -1.0;
		TArray<FVector2d, TInlineAllocator<16>> Clipped;
		for (int32 Edge = 0; Edge < InClip.Num(); ++Edge)
		{
			if (OutPolygon.IsEmpty())
			{
				break;
			}
			const FVector2d& A = InClip[Edge];
			const FVector2d& B = InClip[(Edge + 1) % InClip.Num()];
			Clipped.Reset();
			for (int32 Point = 0; Point < OutPolygon.Num(); ++Point)
			{
				const FVector2d& P = OutPolygon[Point];
				const FVector2d& Q = OutPolygon[(Point + 1) % OutPolygon.Num()];
				const double DP = Sign * Orient(A, B, P);
				const double DQ = Sign * Orient(A, B, Q);
				if (DP >= 0.0)
				{
					Clipped.Add(P);
				}
				if ((DP < 0.0) != (DQ < 0.0))
				{
					const double T = DP / (DP - DQ);
					Clipped.Add(FVector2d(P.X + T * (Q.X - P.X), P.Y + T * (Q.Y - P.Y)));
				}
			}
			OutPolygon.Reset();
			OutPolygon.Append(Clipped);
		}
	}

	FVector2d MapBarycentric(const FVector2d& InPoint, const FVector2d (&InDst)[3], const FVector2d (&InSrc)[3])
	{
		const double Area = Orient(InDst[0], InDst[1], InDst[2]);
		const double W0 = Orient(InPoint, InDst[1], InDst[2]) / Area;
		const double W1 = Orient(InDst[0], InPoint, InDst[2]) / Area;
		return FVector2d(W0 * InSrc[0].X + W1 * InSrc[1].X + (1.0 - W0 - W1) * InSrc[2].X,
			W0 * InSrc[0].Y + W1 * InSrc[1].Y + (1.0 - W0 - W1) * InSrc[2].Y);
	}
}

namespace UE::CharacterEditTools::Tattoo::UVUtils
{
	using UE::Geometry::Orient;

	FVector2D Rotate(const FVector2D& InPoint, double InDegrees)
	{
		double Sin = 0.0;
		double Cos = 1.0;
		FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(InDegrees));
		return FVector2D(Cos * InPoint.X - Sin * InPoint.Y, Sin * InPoint.X + Cos * InPoint.Y);
	}

	FVector2D HandlePoint(const FVector2D& InCenter, const FVector2D& InSize, double InDegrees, const FVector2D& InHandle)
	{
		return InCenter + Rotate((InHandle - FVector2D(0.5, 0.5)) * InSize, InDegrees);
	}

	FVector2D Resize(const FVector2D& InCenter, const FVector2D& InSize, double InDegrees, const FVector2D& InHandle,
		const FVector2D& InPointerUV, bool bInAspectLocked, double InMinSize, double InMaxSize)
	{
		// The pointer in the layer's local frame; the layer resizes about its centre, so |local| * 2 is the new extent.
		const FVector2D Local = Rotate(InPointerUV - InCenter, -InDegrees);
		const bool bHorizontal = InHandle.X != 0.5;
		const bool bVertical = InHandle.Y != 0.5;
		FVector2D Result(
			bHorizontal ? FMath::Clamp(FMath::Abs(Local.X) * 2.0, InMinSize, InMaxSize) : InSize.X,
			bVertical ? FMath::Clamp(FMath::Abs(Local.Y) * 2.0, InMinSize, InMaxSize) : InSize.Y);

		if (bInAspectLocked && InSize.X > 0.0 && InSize.Y > 0.0)
		{
			// Corners follow the dominant axis; edge handles drive both axes. The scale is clamped so neither axis
			// leaves [InMinSize, InMaxSize].
			const double HorizontalScale = Result.X / InSize.X;
			const double VerticalScale = Result.Y / InSize.Y;
			const double Scale = bHorizontal && bVertical
				? (FMath::Abs(HorizontalScale - 1.0) >= FMath::Abs(VerticalScale - 1.0) ? HorizontalScale : VerticalScale)
				: bHorizontal ? HorizontalScale : VerticalScale;
			const double MinScale = InMinSize / FMath::Min(InSize.X, InSize.Y);
			const double MaxScale = InMaxSize / FMath::Max(InSize.X, InSize.Y);
			if (MinScale <= MaxScale)
			{
				Result = InSize * FMath::Clamp(Scale, MinScale, MaxScale);
			}
			else
			{
				// An existing aspect ratio outside the handle range cannot satisfy both limits with one scale.
				Result = InSize * Scale;
				Result.X = FMath::Clamp(Result.X, InMinSize, InMaxSize);
				Result.Y = FMath::Clamp(Result.Y, InMinSize, InMaxSize);
			}
		}
		return Result;
	}

	bool Contains(const FCharacterTattooBuilderUVPlacement& InPlacement, const FVector2D& InUV)
	{
		const FVector2D Local = Rotate(InUV - InPlacement.Center, -InPlacement.RotationDegrees);
		return FMath::Abs(Local.X) <= InPlacement.Size.X * 0.5 && FMath::Abs(Local.Y) <= InPlacement.Size.Y * 0.5;
	}

	FBox2D Bounds(const FCharacterTattooBuilderUVPlacement& InPlacement)
	{
		double Sin = 0.0;
		double Cos = 1.0;
		FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(static_cast<double>(InPlacement.RotationDegrees)));
		const double W = FMath::Abs(InPlacement.Size.X);
		const double H = FMath::Abs(InPlacement.Size.Y);
		const FVector2D Extent(
			(FMath::Abs(Cos) * W + FMath::Abs(Sin) * H) * 0.5,
			(FMath::Abs(Sin) * W + FMath::Abs(Cos) * H) * 0.5);
		return FBox2D(InPlacement.Center - Extent, InPlacement.Center + Extent);
	}

	FGuid FindTopmostUVLayer(const FCharacterTattooBuilderState& InState, FName InSurface, const FVector2D& InUV)
	{
		if (InUV.ContainsNaN())
		{
			return FGuid();
		}

		for (int32 Index = InState.Layers.Num() - 1; Index >= 0; --Index)
		{
			const FCharacterTattooBuilderLayer& Layer = InState.Layers[Index];
			if (Layer.Kind != ECharacterTattooBuilderLayerKind::UV || Layer.UV.Surface != InSurface || !Layer.bVisible
				|| Layer.UV.Size.X <= 0.0 || Layer.UV.Size.Y <= 0.0)
			{
				continue;
			}

			// Rectangle selection like the prototype canvas: transparent artwork pixels count.
			if (Contains(Layer.UV, InUV))
			{
				return Layer.Id;
			}
		}
		return FGuid();
	}

	void FindUVOverlaps(TConstArrayView<FVector2d> InSourceUVs, TConstArrayView<FVector2d> InTargetUVs, TArray<FUVOverlap>& OutOverlaps)
	{
		OutOverlaps.Reset();
		const int32 NumTriangles = FMath::Min(InSourceUVs.Num(), InTargetUVs.Num()) / 3;
		auto GetTriangle = [](TConstArrayView<FVector2d> InUVs, int32 InTriangle, FVector2d (&OutCorners)[3])
		{
			OutCorners[0] = InUVs[InTriangle * 3 + 0];
			OutCorners[1] = InUVs[InTriangle * 3 + 1];
			OutCorners[2] = InUVs[InTriangle * 3 + 2];
		};

		// Candidate pairs from a 128-cell grid over the non-degenerate target triangles (earlier index first).
		TMap<FIntPoint, TArray<int32>> Grid;
		TSet<TPair<int32, int32>> Pairs;
		TArray<FVector2d> TriangleMins;
		TArray<FVector2d> TriangleMaxs;
		TArray<uint8> bTriangleValid;
		TriangleMins.SetNum(NumTriangles);
		TriangleMaxs.SetNum(NumTriangles);
		bTriangleValid.Init(0, NumTriangles);
		TArray<int32> LargeTriangles;
		constexpr int64 MaxGridCellsPerTriangle = 4096;
		auto AddPair = [&Pairs](int32 InEarlier, int32 InLater)
		{
			Pairs.Add(TPair<int32, int32>(InEarlier, InLater));
		};
		auto BoundsOverlap = [&TriangleMins, &TriangleMaxs](int32 InA, int32 InB)
		{
			return TriangleMins[InA].X <= TriangleMaxs[InB].X && TriangleMaxs[InA].X >= TriangleMins[InB].X
				&& TriangleMins[InA].Y <= TriangleMaxs[InB].Y && TriangleMaxs[InA].Y >= TriangleMins[InB].Y;
		};
		for (int32 Index = 0; Index < NumTriangles; ++Index)
		{
			FVector2d T[3];
			GetTriangle(InTargetUVs, Index, T);
			if (FMath::Abs(Orient(T[0], T[1], T[2])) < 1e-14 || !FMath::IsFinite(T[0].X) || !FMath::IsFinite(T[0].Y)
				|| !FMath::IsFinite(T[1].X) || !FMath::IsFinite(T[1].Y) || !FMath::IsFinite(T[2].X) || !FMath::IsFinite(T[2].Y))
			{
				continue;
			}
			TriangleMins[Index] = FVector2d(FMath::Min3(T[0].X, T[1].X, T[2].X), FMath::Min3(T[0].Y, T[1].Y, T[2].Y));
			TriangleMaxs[Index] = FVector2d(FMath::Max3(T[0].X, T[1].X, T[2].X), FMath::Max3(T[0].Y, T[1].Y, T[2].Y));
			bTriangleValid[Index] = 1;

			const double LowXValue = FMath::FloorToDouble(TriangleMins[Index].X * 128.0);
			const double LowYValue = FMath::FloorToDouble(TriangleMins[Index].Y * 128.0);
			const double HighXValue = FMath::FloorToDouble(TriangleMaxs[Index].X * 128.0);
			const double HighYValue = FMath::FloorToDouble(TriangleMaxs[Index].Y * 128.0);
			const bool bGridRangeSafe = LowXValue >= MIN_int32 && LowYValue >= MIN_int32 && HighXValue < MAX_int32 && HighYValue < MAX_int32;
			const int64 LowX = bGridRangeSafe ? static_cast<int64>(LowXValue) : 0;
			const int64 LowY = bGridRangeSafe ? static_cast<int64>(LowYValue) : 0;
			const int64 HighX = bGridRangeSafe ? static_cast<int64>(HighXValue) : 0;
			const int64 HighY = bGridRangeSafe ? static_cast<int64>(HighYValue) : 0;
			const int64 SpanX = bGridRangeSafe ? HighX - LowX + 1 : MaxGridCellsPerTriangle + 1;
			const int64 SpanY = bGridRangeSafe ? HighY - LowY + 1 : MaxGridCellsPerTriangle + 1;
			if (!bGridRangeSafe || SpanX > MaxGridCellsPerTriangle || SpanY > MaxGridCellsPerTriangle
				|| SpanX * SpanY > MaxGridCellsPerTriangle)
			{
				// Huge or out-of-range UVs use an exact AABB broad phase instead of allocating unbounded grid cells.
				for (int32 Other = 0; Other < Index; ++Other)
				{
					if (bTriangleValid[Other] && BoundsOverlap(Other, Index))
					{
						AddPair(Other, Index);
					}
				}
				LargeTriangles.Add(Index);
				continue;
			}

			for (const int32 Other : LargeTriangles)
			{
				if (BoundsOverlap(Other, Index))
				{
					AddPair(Other, Index);
				}
			}
			for (int64 X = LowX; X <= HighX; ++X)
			{
				for (int64 Y = LowY; Y <= HighY; ++Y)
				{
					TArray<int32>& Cell = Grid.FindOrAdd(FIntPoint(static_cast<int32>(X), static_cast<int32>(Y)));
					for (const int32 Other : Cell)
					{
						AddPair(Other, Index);
					}
					Cell.Add(Index);
				}
			}
		}

		TArray<TPair<int32, int32>> SortedPairs = Pairs.Array();
		SortedPairs.Sort([](const TPair<int32, int32>& InLeft, const TPair<int32, int32>& InRight)
		{
			return InLeft.Key != InRight.Key ? InLeft.Key < InRight.Key : InLeft.Value < InRight.Value;
		});

		TArray<FVector2d> Polygon;
		for (const TPair<int32, int32>& Pair : SortedPairs)
		{
			FVector2d TargetA[3];
			FVector2d TargetB[3];
			GetTriangle(InTargetUVs, Pair.Key, TargetA);
			GetTriangle(InTargetUVs, Pair.Value, TargetB);
			Geometry::ClipConvex(TargetA, TargetB, Polygon);
			if (Polygon.Num() < 3)
			{
				continue;
			}
			const double Area = Geometry::PolygonArea(Polygon);
			if (Area < 1e-12)
			{
				continue;
			}

			FVector2d SourceA[3];
			FVector2d SourceB[3];
			GetTriangle(InSourceUVs, Pair.Key, SourceA);
			GetTriangle(InSourceUVs, Pair.Value, SourceB);
			FUVOverlap& Overlap = OutOverlaps.AddDefaulted_GetRef();
			Overlap.TriangleA = Pair.Key;
			Overlap.TriangleB = Pair.Value;
			Overlap.Area = Area;
			for (const FVector2d& Point : Polygon)
			{
				const FVector2d MappedA = Geometry::MapBarycentric(Point, TargetA, SourceA);
				const FVector2d MappedB = Geometry::MapBarycentric(Point, TargetB, SourceB);
				Overlap.MaxSourceDisagreement = FMath::Max(Overlap.MaxSourceDisagreement, FMath::Max(FMath::Abs(MappedA.X - MappedB.X), FMath::Abs(MappedA.Y - MappedB.Y)));
				Overlap.SourceBounds += MappedA;
				Overlap.SourceBounds += MappedB;
			}
		}
	}
}

namespace UE::CharacterEditTools::Tattoo::OutputReadback
{
	bool ReadTattooOutputLinear(FTextureRenderTargetResource* InResource, TArray<FLinearColor>& OutPixels, FReadSurfaceDataFlags InFloatFlags)
	{
		OutPixels.Reset();
		FRHITexture* Texture = InResource ? InResource->GetRenderTargetTexture().GetReference() : nullptr;
		if (!Texture)
		{
			return false;
		}
		const EPixelFormat Format = Texture->GetFormat();
		if (Format == PF_R8 && RHIGetInterfaceType() == ERHIInterfaceType::Metal)
		{
			// Metal's FColor conversion does not support PF_R8; fail cleanly instead of returning invalid pixels.
			return false;
		}
		if (Format != PF_R8G8B8A8 && Format != PF_B8G8R8A8 && Format != PF_G8 && Format != PF_R8)
		{
			return InResource->ReadLinearColorPixels(OutPixels, InFloatFlags);
		}
		TArray<FColor> Bytes;
		FReadSurfaceDataFlags Flags(RCM_UNorm);
		Flags.SetLinearToGamma(false);
		if (!InResource->ReadPixels(Bytes, Flags))
		{
			return false;
		}
		const bool bSRGB = EnumHasAnyFlags(Texture->GetFlags(), TexCreate_SRGB);
		OutPixels.SetNumUninitialized(Bytes.Num());
		for (int32 Index = 0; Index < Bytes.Num(); ++Index)
		{
			const FColor C = Bytes[Index];
			if (Format == PF_G8 || Format == PF_R8)
			{
				const float V = C.R / 255.f;
				OutPixels[Index] = FLinearColor(V, V, V, V);
			}
			else
			{
				OutPixels[Index] = bSRGB ? FLinearColor(C) : FLinearColor(C.R / 255.f, C.G / 255.f, C.B / 255.f, C.A / 255.f);
				OutPixels[Index].A = C.A / 255.f;
			}
		}
		return true;
	}

	bool ReadTattooOutputFloat16(FTextureRenderTargetResource* InResource, TArray<FFloat16Color>& OutPixels)
	{
		OutPixels.Reset();
		FRHITexture* Texture = InResource ? InResource->GetRenderTargetTexture().GetReference() : nullptr;
		if (Texture && Texture->GetFormat() == PF_FloatRGBA)
		{
			return InResource->ReadFloat16Pixels(OutPixels);
		}
		TArray<FLinearColor> Linear;
		if (!ReadTattooOutputLinear(InResource, Linear))
		{
			return false;
		}
		OutPixels.SetNumUninitialized(Linear.Num());
		for (int32 Index = 0; Index < Linear.Num(); ++Index)
		{
			OutPixels[Index] = FFloat16Color(Linear[Index]);
		}
		return true;
	}
}
