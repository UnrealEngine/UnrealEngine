// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Core/CharacterTattooBuilderAnchors.h"

#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "VectorTypes.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderAnchors"

namespace UE::CharacterEditTools::Tattoo::Anchors::Private
{
	/** stamp_orientation.UprightFrames.POLE_SINE. */
	const double PoleSine = FMath::Sin(FMath::DegreesToRadians(20.0));

	/** Barycentric of InPoint in the 2D triangle (InA, InB, InC), prototype _reject_uv_overlap weights; false when degenerate. */
	bool Barycentric2D(const FVector2d& InPoint, const FVector2d& InA, const FVector2d& InB, const FVector2d& InC, FVector3d& OutWeights)
	{
		using UE::Geometry::Orient;
		const double Det = Orient(InA, InB, InC);
		if (FMath::Abs(Det) < 1e-14)
		{
			return false;
		}
		const double W0 = Orient(InPoint, InB, InC) / Det;
		const double W1 = Orient(InA, InPoint, InC) / Det;
		OutWeights = FVector3d(W0, W1, 1.0 - W0 - W1);
		return true;
	}

	bool IsInside(const FVector3d& InWeights)
	{
		constexpr double Tolerance = 1e-9;
		return InWeights.X >= -Tolerance && InWeights.Y >= -Tolerance && InWeights.Z >= -Tolerance;
	}

	FVector3d Clamped(const FVector3d& InWeights)
	{
		const FVector3d Result(FMath::Max(0.0, InWeights.X), FMath::Max(0.0, InWeights.Y), FMath::Max(0.0, InWeights.Z));
		const double Sum = Result.X + Result.Y + Result.Z;
		return Sum > 0.0 ? Result / Sum : FVector3d(1.0 / 3.0);
	}

	/** The unique skin triangle of InSurface whose UV0 contains InUV (coincident 3D points on shared edges count once). */
	bool FindTriangleAtUV(const FCharacterTattooBuilderSkinSurface& InSurface, const FVector2d& InUV, int32& OutTriangle, FVector3d& OutBarycentric, FText& OutError)
	{
		const TArray<int32>& Indices = InSurface.Data->Indices;
		const TArray<FVector2f>& UVs = InSurface.Data->UV0s;
		TArray<int32> Candidates;
		InSurface.UVIndex.Query(InUV - FVector2d(1e-9), InUV + FVector2d(1e-9), Candidates);

		OutTriangle = INDEX_NONE;
		FVector3d FirstPoint = FVector3d::ZeroVector;
		for (const int32 Triangle : Candidates)
		{
			FVector3d Weights;
			if (!Barycentric2D(InUV, FVector2d(UVs[Indices[Triangle * 3]]), FVector2d(UVs[Indices[Triangle * 3 + 1]]), FVector2d(UVs[Indices[Triangle * 3 + 2]]), Weights)
				|| !IsInside(Weights))
			{
				continue;
			}
			Weights = Clamped(Weights);
			const FVector3d Point = InSurface.PointAt(Triangle, Weights);
			if (OutTriangle == INDEX_NONE)
			{
				OutTriangle = Triangle;
				OutBarycentric = Weights;
				FirstPoint = Point;
			}
			else if (FVector3d::Distance(Point, FirstPoint) > 0.002)
			{
				// Prototype UV0 overlap tolerance: two skin places share this UV.
				OutError = FText::Format(LOCTEXT("AmbiguousUV", "UV ({1}, {2}) of {0} is on an ambiguous UV0 overlap (two skin places share it)."),
					FText::FromName(InSurface.Surface), FText::AsNumber(InUV.X), FText::AsNumber(InUV.Y));
				return false;
			}
		}
		if (OutTriangle == INDEX_NONE)
		{
			OutError = FText::Format(LOCTEXT("UVOffSkin", "UV ({1}, {2}) is not on the skin of {0}."), FText::FromName(InSurface.Surface),
				FText::AsNumber(InUV.X), FText::AsNumber(InUV.Y));
			return false;
		}
		return true;
	}

	bool IsUnit(const FVector& InAxis)
	{
		return !InAxis.ContainsNaN() && FMath::Abs(InAxis.Dot(InAxis) - 1.0) <= 1e-5;
	}
}

namespace UE::CharacterEditTools::Tattoo::Anchors
{
	bool MakeFromSurfacePoint(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, FName InSurface, int32 InTriangle, const FVector& InBarycentric,
		FCharacterTattooBuilderSurfaceAnchor& OutAnchor, FText& OutError)
	{
		using namespace Private;

		const int32 SurfaceIndex = InSnapshot.FindSurface(InSurface);
		if (SurfaceIndex == INDEX_NONE)
		{
			OutError = FText::Format(LOCTEXT("NoSkinSurface", "{0} has no skin geometry on this body, so stamps can't be anchored on it."), FText::FromName(InSurface));
			return false;
		}
		const FCharacterTattooBuilderSkinSurface& Surface = *InSnapshot.Surfaces[SurfaceIndex];
		if (InTriangle < 0 || InTriangle >= Surface.Data->GetNumTriangles())
		{
			OutError = FText::Format(LOCTEXT("TriangleRange", "Triangle {1} is outside the {2} skin triangles of {0}."), FText::FromName(InSurface),
				FText::AsNumber(InTriangle), FText::AsNumber(Surface.Data->GetNumTriangles()));
			return false;
		}
		// Prototype Anchor.validate barycentric tolerances.
		const FVector& B = InBarycentric;
		if (B.ContainsNaN() || B.GetMin() < -1e-6 || B.GetMax() > 1.000001 || FMath::Abs(B.X + B.Y + B.Z - 1.0) > 1e-5)
		{
			OutError = FText::Format(LOCTEXT("BadBarycentric", "Barycentric ({0}, {1}, {2}) must be in [0, 1] and sum to 1."), FText::AsNumber(B.X), FText::AsNumber(B.Y), FText::AsNumber(B.Z));
			return false;
		}

		// Surface.anchor_at: interpolated unit corner normals.
		const TArray<int32>& Indices = Surface.Data->Indices;
		FVector3d Normal = FVector3d::ZeroVector;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Normal += Surface.UnitNormals[Indices[InTriangle * 3 + Corner]] * B[Corner];
		}
		if (Normal.Length() < 1e-12)
		{
			OutError = LOCTEXT("DegenerateFrame", "The skin normal at this point is degenerate (opposite corner normals).");
			return false;
		}
		Normal.Normalize();

		// stamp_orientation (single sample, no history): right = cross(normal, +Z), pole fallback = anchor_at's projected hint.
		FVector3d Right;
		const FVector3d Horizontal = Normal.Cross(FVector3d::UnitZ());
		if (Horizontal.Dot(Horizontal) < PoleSine * PoleSine)
		{
			const FVector3d Hint = FVector3d::UnitX();
			Right = Hint - Normal * Normal.Dot(Hint);
			if (Right.Dot(Right) < 1e-12)
			{
				const FVector3d Other = FMath::Abs(Normal.X) < 0.8 ? FVector3d::UnitX() : FVector3d::UnitY();
				Right = Other - Normal * Normal.Dot(Other);
			}
			Right.Normalize();
		}
		else
		{
			Right = Horizontal.GetUnsafeNormal();
		}
		// Handedness -1 (UE outward normal with screen right/up): up = unit(cross(right, normal)).
		const FVector3d Up = Right.Cross(Normal).GetSafeNormal(1e-24);

		OutAnchor.Surface = InSurface;
		OutAnchor.SurfaceRevision = Surface.Data->TopologyRevision;
		OutAnchor.Triangle = InTriangle;
		OutAnchor.Barycentric = InBarycentric;
		OutAnchor.Right = Right;
		OutAnchor.Up = Up;
		OutAnchor.Normal = Normal;
		OutError = FText::GetEmpty();
		return true;
	}

	bool MakeFromUV(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, const UCharacterTattooBuilderSurfaceData* InTransferData, FName InSurface,
		const FVector2D& InUV, FCharacterTattooBuilderSurfaceAnchor& OutAnchor, FText& OutError)
	{
		using namespace Private;

		if (InUV.ContainsNaN())
		{
			OutError = LOCTEXT("NonFiniteUV", "The UV must be finite.");
			return false;
		}
		const int32 SurfaceIndex = InSnapshot.FindSurface(InSurface);
		if (SurfaceIndex == INDEX_NONE)
		{
			OutError = FText::Format(LOCTEXT("NoSkinSurfaceUV", "{0} has no skin geometry on this body, so stamps can't be anchored on it."), FText::FromName(InSurface));
			return false;
		}
		const FCharacterTattooBuilderSkinSurface& Surface = *InSnapshot.Surfaces[SurfaceIndex];

		FVector2d TargetUV(InUV);
		if (InTransferData)
		{
			// Transfer surface: authoring UV (TattooUV) -> transfer triangle -> target UV0.
			for (const FBox2f& Region : InTransferData->AmbiguousTargetRegions)
			{
				if (Region.IsInsideOrOn(FVector2f(InUV)))
				{
					OutError = FText::Format(LOCTEXT("AmbiguousTransferUV", "UV ({1}, {2}) of {0} is in an ambiguous region of this body's UV layout."),
						FText::FromName(InSurface), FText::AsNumber(InUV.X), FText::AsNumber(InUV.Y));
					return false;
				}
			}
			const TArray<FVector2f>& Source = InTransferData->TransferSourceUVs;
			const TArray<FVector2f>& Target = InTransferData->TransferTargetUVs;
			bool bFound = false;
			for (int32 Triangle = 0; Triangle * 3 + 2 < Source.Num() && Triangle * 3 + 2 < Target.Num(); ++Triangle)
			{
				FVector3d Weights;
				if (Barycentric2D(TargetUV, FVector2d(Source[Triangle * 3]), FVector2d(Source[Triangle * 3 + 1]), FVector2d(Source[Triangle * 3 + 2]), Weights) && IsInside(Weights))
				{
					Weights = Clamped(Weights);
					TargetUV = FVector2d(Target[Triangle * 3]) * Weights.X + FVector2d(Target[Triangle * 3 + 1]) * Weights.Y + FVector2d(Target[Triangle * 3 + 2]) * Weights.Z;
					bFound = true;
					break;
				}
			}
			if (!bFound)
			{
				OutError = FText::Format(LOCTEXT("TransferOffSkin", "UV ({1}, {2}) is outside the UV layout of {0} on this body."), FText::FromName(InSurface),
					FText::AsNumber(InUV.X), FText::AsNumber(InUV.Y));
				return false;
			}
		}

		int32 Triangle = INDEX_NONE;
		FVector3d Barycentric;
		if (!FindTriangleAtUV(Surface, TargetUV, Triangle, Barycentric, OutError))
		{
			return false;
		}
		return MakeFromSurfacePoint(InSnapshot, InSurface, Triangle, FVector(Barycentric), OutAnchor, OutError);
	}

	bool Resolve(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, const FCharacterTattooBuilderSurfaceAnchor& InAnchor, FText& OutError)
	{
		using namespace Private;

		const int32 SurfaceIndex = InSnapshot.FindSurface(InAnchor.Surface);
		if (SurfaceIndex == INDEX_NONE)
		{
			OutError = FText::Format(LOCTEXT("ResolveNoSurface", "The stamp is anchored on {0}, which has no skin geometry on this body."), FText::FromName(InAnchor.Surface));
			return false;
		}
		const UCharacterTattooBuilderSurfaceData& Data = *InSnapshot.Surfaces[SurfaceIndex]->Data;
		if (InAnchor.SurfaceRevision != Data.TopologyRevision)
		{
			// Anchors key on the topology; another body (or rebuilt topology) needs SetStampAnchor.
			OutError = FText::Format(LOCTEXT("ResolveRevision", "The stamp anchor belongs to a different or changed {0} skin topology; re-place it."), FText::FromName(InAnchor.Surface));
			return false;
		}
		if (InAnchor.Triangle < 0 || InAnchor.Triangle >= Data.GetNumTriangles())
		{
			OutError = FText::Format(LOCTEXT("ResolveTriangle", "The stamp anchor triangle {1} is outside the {2} skin triangles of {0}."), FText::FromName(InAnchor.Surface),
				FText::AsNumber(InAnchor.Triangle), FText::AsNumber(Data.GetNumTriangles()));
			return false;
		}
		const FVector& B = InAnchor.Barycentric;
		if (B.ContainsNaN() || B.GetMin() < -1e-6 || B.GetMax() > 1.000001 || FMath::Abs(B.X + B.Y + B.Z - 1.0) > 1e-5)
		{
			OutError = LOCTEXT("ResolveBarycentric", "The stamp anchor has invalid barycentrics.");
			return false;
		}
		// Anchor.validate: orthonormal, |det| = 1 (either handedness: prototype v1 anchors are right-handed, native ones left-handed).
		const FVector& R = InAnchor.Right;
		const FVector& U = InAnchor.Up;
		const FVector& N = InAnchor.Normal;
		if (!IsUnit(R) || !IsUnit(U) || !IsUnit(N) || FMath::Abs(R.Dot(U)) > 1e-5 || FMath::Abs(R.Dot(N)) > 1e-5 || FMath::Abs(U.Dot(N)) > 1e-5
			|| FMath::Abs(R.Cross(U).Dot(N)) < 0.99999)
		{
			OutError = LOCTEXT("ResolveFrame", "The stamp anchor orientation must be orthonormal.");
			return false;
		}
		OutError = FText::GetEmpty();
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
