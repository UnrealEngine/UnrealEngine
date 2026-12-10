// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderTestUtils.h"
#include "Misc/SecureHash.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderAnchors.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderStampProjection.h"
#include "UObject/StrongObjectPtr.h"

/**
 * Fixtures of the CPU reference tests (Projection.*, Seams.*): prototype-style corner surfaces (every triangle corner its own vertex,
 * like surface_stamp.Surface), snapshots and projections.
 */
namespace UE::CharacterEditTools::Tattoo::Tests::Projection
{
	/**
	 * Transient surface data from triangle corners (3 per triangle; positions, normals, UV0), welded by FinalizeTestGeometry.
	 * TopologyRevision hashes the UVs and the welded connectivity; GeometryRevision also the positions and normals.
	 */
	inline UCharacterTattooBuilderSurfaceData* MakeCornerData(const TArray<FVector3f>& InPositions, const TArray<FVector3f>& InNormals, const TArray<FVector2f>& InUVs,
		const FString& InTopologyRevision = FString())
	{
		UCharacterTattooBuilderSurfaceData* Data = NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
		Data->Positions = InPositions;
		Data->Normals = InNormals;
		Data->UV0s = InUVs;
		for (int32 Index = 0; Index < InPositions.Num(); ++Index)
		{
			Data->Indices.Add(Index);
		}
		FinalizeTestGeometry(Data);

		FSHA1 Topology;
		Topology.Update(reinterpret_cast<const uint8*>(Data->UV0s.GetData()), Data->UV0s.Num() * sizeof(FVector2f));
		Topology.Update(reinterpret_cast<const uint8*>(Data->Adjacency.GetData()), Data->Adjacency.Num() * sizeof(int32));
		Topology.Final();
		FSHAHash TopologyHash;
		Topology.GetHash(TopologyHash.Hash);
		Data->TopologyRevision = InTopologyRevision.IsEmpty() ? TopologyHash.ToString() : InTopologyRevision;

		FSHA1 Geometry;
		Geometry.UpdateWithString(*Data->TopologyRevision, Data->TopologyRevision.Len());
		Geometry.Update(reinterpret_cast<const uint8*>(Data->Positions.GetData()), Data->Positions.Num() * sizeof(FVector3f));
		Geometry.Update(reinterpret_cast<const uint8*>(Data->Normals.GetData()), Data->Normals.Num() * sizeof(FVector3f));
		Geometry.Final();
		FSHAHash GeometryHash;
		Geometry.GetHash(GeometryHash.Hash);
		Data->GeometryRevision = GeometryHash.ToString();
		Data->Revision = Data->GeometryRevision;
		return Data;
	}

	/** test_surface_stamp.plane: a 20 cm square at z = 0 (two triangles, normals +Z), optional UV seam and extra corners. */
	inline UCharacterTattooBuilderSurfaceData* MakePlane(bool bInSeam = false, const TArray<FVector3f>& InExtra = {}, const TArray<FVector2f>& InExtraUVs = {},
		const TArray<FVector3f>& InExtraNormals = {})
	{
		TArray<FVector3f> Positions = { { -10, -10, 0 }, { 10, -10, 0 }, { 10, 10, 0 }, { -10, -10, 0 }, { 10, 10, 0 }, { -10, 10, 0 } };
		TArray<FVector2f> UVs = { { 0, 0 }, { .45f, 0 }, { .45f, .45f }, { 0, 0 }, { .45f, .45f }, { 0, .45f } };
		if (bInSeam)
		{
			UVs[3] = { .5f, 0 };
			UVs[4] = { .95f, .45f };
			UVs[5] = { .5f, .45f };
		}
		TArray<FVector3f> Normals;
		Normals.Init(FVector3f(0, 0, 1), 6);
		Positions.Append(InExtra);
		UVs.Append(InExtraUVs);
		Normals.Append(InExtraNormals);
		return MakeCornerData(Positions, Normals, UVs);
	}

	/** test_multi_surface.half: the strip x0..x1 at height z (two triangles, ids 13 and 27 there; triangles 0 and 1 here). */
	inline UCharacterTattooBuilderSurfaceData* MakeHalf(float InX0, float InX1, float InZ = 0.f, const FVector3f& InNormal = FVector3f(0, 0, 1))
	{
		const TArray<FVector3f> Positions = { { InX0, -10, InZ }, { InX1, -10, InZ }, { InX1, 10, InZ }, { InX0, -10, InZ }, { InX1, 10, InZ }, { InX0, 10, InZ } };
		const TArray<FVector2f> UVs = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
		TArray<FVector3f> Normals;
		Normals.Init(InNormal, 6);
		return MakeCornerData(Positions, Normals, UVs);
	}

	/** InSeamToleranceCm of a snapshot that never joins surfaces. */
	constexpr double NoSeams = -1.0;

	/** Keeps the transient data alive for the test and builds the snapshot of InSurfaces (reference geometry); matching boundaries join within InSeamToleranceCm. */
	struct FSnapshotFixture
	{
		TArray<TStrongObjectPtr<UCharacterTattooBuilderSurfaceData>> Data;
		TSharedPtr<const FCharacterTattooBuilderSkinSnapshot> Snapshot;
		TArray<FText> Warnings;
		FText Error;

		FSnapshotFixture(const TArray<TPair<FName, UCharacterTattooBuilderSurfaceData*>>& InSurfaces, double InSeamToleranceCm = FCharacterTattooBuilderLimits().SeamEndpointToleranceCm)
		{
			TArray<TSharedPtr<const FCharacterTattooBuilderSkinSurface>> Surfaces;
			for (const TPair<FName, UCharacterTattooBuilderSurfaceData*>& Pair : InSurfaces)
			{
				Data.Emplace(Pair.Value);
				TSharedPtr<FCharacterTattooBuilderSkinSurface> Surface = FCharacterTattooBuilderSkinSurface::Create(Pair.Key, Pair.Value, {}, {}, Error);
				if (Surface)
				{
					Surfaces.Add(MoveTemp(Surface));
				}
			}
			Snapshot = FCharacterTattooBuilderSkinSnapshot::Create(MoveTemp(Surfaces), InSeamToleranceCm, Warnings);
		}
	};

	/**
	 * Prototype Surface.anchor_at with its default right hint and handedness 1 (the frame of the prototype tests): the native upright
	 * rule (MakeFromSurfacePoint, handedness -1) with Up negated. Exact for the tests' +Z skin, where both use the projected (1, 0, 0) hint.
	 */
	inline FCharacterTattooBuilderSurfaceAnchor AnchorAt(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, FName InSurface, int32 InTriangle, const FVector& InBarycentric)
	{
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		FText Error;
		UE::CharacterEditTools::Tattoo::Anchors::MakeFromSurfacePoint(InSnapshot, InSurface, InTriangle, InBarycentric, Anchor, Error);
		Anchor.Up = -Anchor.Up;
		return Anchor;
	}

	/** A stamp layer with the prototype Stamp defaults (12 x 12 cm, depth 4, min facing .25). */
	inline FCharacterTattooBuilderLayer MakeStamp(const FCharacterTattooBuilderSurfaceAnchor& InAnchor, const FVector2D& InSizeCm = FVector2D(12.0, 12.0), float InRotation = 0.f,
		float InDepthCm = 4.f, float InMinFacing = 0.25f, ECharacterTattooBuilderStampScope InScope = ECharacterTattooBuilderStampScope::Skin)
	{
		return MakeStampLayer(InAnchor, InSizeCm, nullptr, InRotation, InDepthCm, 1.f, InScope, InMinFacing);
	}

	struct FProjectionResult
	{
		bool bSucceeded = false;
		FCharacterTattooBuilderProjectedPatch Patch;
		FText Error;
	};

	inline FProjectionResult Project(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, const FCharacterTattooBuilderLayer& InLayer, int32 InMaxTriangles = 20000,
		TFunction<bool()> InCancel = []() { return false; }, bool bInExact = true)
	{
		FProjectionResult Result;
		Result.bSucceeded = FCharacterTattooBuilderStampProjection::Project(InSnapshot, InLayer, InMaxTriangles, bInExact, bInExact, [&InCancel]() { return InCancel(); },
			Result.Patch, Result.Error);
		return Result;
	}

	/** Projector-space area of the patch on one surface (INDEX_NONE = all): the prototype's coverage. */
	inline double Coverage(const FCharacterTattooBuilderProjectedPatch& InPatch, int32 InSurface = INDEX_NONE)
	{
		double Sum = 0.0;
		for (int32 Surface = 0; Surface < InPatch.PerSurface.Num(); ++Surface)
		{
			const TSharedPtr<const FCharacterTattooBuilderStampPatch>& Patch = InPatch.PerSurface[Surface];
			if (!Patch || (InSurface != INDEX_NONE && Surface != InSurface))
			{
				continue;
			}
			for (int32 Index = 0; Index + 2 < Patch->ProjectorCorners.Num(); Index += 3)
			{
				const FVector4f& A = Patch->ProjectorCorners[Index];
				const FVector4f& B = Patch->ProjectorCorners[Index + 1];
				const FVector4f& C = Patch->ProjectorCorners[Index + 2];
				Sum += FMath::Abs((double(B.X) - A.X) * (double(C.Y) - A.Y) - (double(B.Y) - A.Y) * (double(C.X) - A.X)) * 0.5;
			}
		}
		return Sum;
	}

	/** Source triangles of InSurface's patch triangles (the face whose UV0 holds each patch triangle's UV centroid), sorted, unique. */
	inline TArray<int32> PatchFaces(const FCharacterTattooBuilderProjectedPatch& InPatch, const FCharacterTattooBuilderSkinSnapshot& InSnapshot, int32 InSurface = 0)
	{
		TArray<int32> Faces;
		if (!InPatch.PerSurface.IsValidIndex(InSurface) || !InPatch.PerSurface[InSurface])
		{
			return Faces;
		}
		const UCharacterTattooBuilderSurfaceData& Data = *InSnapshot.Surfaces[InSurface]->Data;
		const TArray<FVector2f>& UVs = InPatch.PerSurface[InSurface]->TargetUVs;
		for (int32 Index = 0; Index + 2 < UVs.Num(); Index += 3)
		{
			const FVector2d P = (FVector2d(UVs[Index]) + FVector2d(UVs[Index + 1]) + FVector2d(UVs[Index + 2])) / 3.0;
			for (int32 Triangle = 0; Triangle < Data.GetNumTriangles(); ++Triangle)
			{
				const FVector2d A(Data.UV0s[Data.Indices[Triangle * 3]]);
				const FVector2d B(Data.UV0s[Data.Indices[Triangle * 3 + 1]]);
				const FVector2d C(Data.UV0s[Data.Indices[Triangle * 3 + 2]]);
				const double D = (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X);
				if (FMath::Abs(D) < 1e-14)
				{
					continue;
				}
				const double W1 = ((P.X - A.X) * (C.Y - A.Y) - (P.Y - A.Y) * (C.X - A.X)) / D;
				const double W2 = ((B.X - A.X) * (P.Y - A.Y) - (B.Y - A.Y) * (P.X - A.X)) / D;
				if (W1 >= -1e-6 && W2 >= -1e-6 && W1 + W2 <= 1.0 + 1e-6)
				{
					Faces.AddUnique(Triangle);
					break;
				}
			}
		}
		Faces.Sort();
		return Faces;
	}

	/** Snapshot surfaces that received patch triangles. */
	inline TArray<int32> AffectedSurfaces(const FCharacterTattooBuilderProjectedPatch& InPatch)
	{
		TArray<int32> Result;
		for (int32 Surface = 0; Surface < InPatch.PerSurface.Num(); ++Surface)
		{
			if (InPatch.PerSurface[Surface] && !InPatch.PerSurface[Surface]->TargetUVs.IsEmpty())
			{
				Result.Add(Surface);
			}
		}
		return Result;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
