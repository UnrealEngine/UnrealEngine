// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderStampBuffers.h"

#include "Algo/StableSort.h"
#include "Misc/Crc.h"
#include "Misc/ScopeLock.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "UObject/ObjectKey.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderStampBuffers"

TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> FCharacterTattooBuilderStampSurfaceGeometry::Create(const FString& InKey,
	TConstArrayView<FVector3f> InPositions, TConstArrayView<FVector3f> InUnitNormals, TConstArrayView<FVector2f> InUV0s, TConstArrayView<int32> InIndices,
	FText* OutError)
{
	auto Fail = [OutError](const FText& InError)
	{
		if (OutError)
		{
			*OutError = InError;
		}
		return nullptr;
	};
	const int32 NumVertices = InPositions.Num();
	if (NumVertices == 0 || InUnitNormals.Num() != NumVertices || InUV0s.Num() != NumVertices || InIndices.IsEmpty() || InIndices.Num() % 3 != 0)
	{
		return Fail(LOCTEXT("StampGeometryCounts", "Stamp surface geometry needs matching positions, normals and UV0 and 3 indices per triangle."));
	}
	TSharedPtr<FCharacterTattooBuilderStampSurfaceGeometry> Geometry = MakeShared<FCharacterTattooBuilderStampSurfaceGeometry>();
	Geometry->Key = InKey;
	Geometry->Vertices.SetNumUninitialized(NumVertices * 2);
	for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
	{
		const FVector3f& P = InPositions[Vertex];
		const FVector3f& N = InUnitNormals[Vertex];
		const FVector2f& UV = InUV0s[Vertex];
		if (!P.ContainsNaN() && !N.ContainsNaN() && FMath::IsFinite(UV.X) && FMath::IsFinite(UV.Y))
		{
			Geometry->Vertices[Vertex * 2] = FVector4f(P.X, P.Y, P.Z, UV.X);
			Geometry->Vertices[Vertex * 2 + 1] = FVector4f(N.X, N.Y, N.Z, UV.Y);
		}
		else
		{
			return Fail(LOCTEXT("StampGeometryFinite", "Stamp surface geometry has non-finite values."));
		}
	}
	Geometry->Indices.SetNumUninitialized(InIndices.Num());
	for (int32 Index = 0; Index < InIndices.Num(); ++Index)
	{
		if (InIndices[Index] < 0 || InIndices[Index] >= NumVertices)
		{
			return Fail(LOCTEXT("StampGeometryIndex", "Stamp surface geometry has an index out of range."));
		}
		Geometry->Indices[Index] = static_cast<uint32>(InIndices[Index]);
	}
	return Geometry;
}

TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> FCharacterTattooBuilderStampSurfaceGeometry::FindOrCreate(const FCharacterTattooBuilderSkinSurface& InSurface,
	FText* OutError)
{
	static FCriticalSection Mutex;
	static TMap<FString, TWeakPtr<const FCharacterTattooBuilderStampSurfaceGeometry>> Cache;

	const UCharacterTattooBuilderSurfaceData* Data = InSurface.Data.Get();
	if (!Data || !Data->HasGeometry())
	{
		if (OutError)
		{
			*OutError = LOCTEXT("StampGeometryNoData", "The surface has no skin geometry.");
		}
		return nullptr;
	}
	const FString BaseKey = InSurface.GeometryKey.IsEmpty() ? Data->GeometryRevision : InSurface.GeometryKey;
	const int32 NormalsBytes = InSurface.UnitNormals.Num() * static_cast<int32>(sizeof(FVector3d));
	const uint32 NormalsHash = FCrc::MemCrc32(InSurface.UnitNormals.GetData(), NormalsBytes);
	const FString Key = FString::Printf(TEXT("%s|Normals:%08x"), *BaseKey, NormalsHash);
	{
		FScopeLock Lock(&Mutex);
		if (TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> Found = Cache.FindRef(Key).Pin())
		{
			return Found;
		}
	}
	TArray<FVector3f> Positions;
	TArray<FVector3f> Normals;
	Positions.Reserve(InSurface.Positions.Num());
	Normals.Reserve(InSurface.UnitNormals.Num());
	for (const FVector3d& P : InSurface.Positions)
	{
		Positions.Add(FVector3f(P));
	}
	for (const FVector3d& N : InSurface.UnitNormals)
	{
		Normals.Add(FVector3f(N));
	}
	TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> Geometry = Create(BaseKey, Positions, Normals, Data->UV0s, Data->Indices, OutError);
	if (Geometry)
	{
		FScopeLock Lock(&Mutex);
		for (auto It = Cache.CreateIterator(); It; ++It)
		{
			if (!It.Value().IsValid())
			{
				It.RemoveCurrent();
			}
		}
		Cache.Add(Key, Geometry);
	}
	return Geometry;
}

namespace UE::CharacterEditTools::Tattoo::Stamps
{
	FProjectorRows MakeProjectorRows(const FCharacterTattooBuilderStampProjector& InProjector)
	{
		const FVector3f Size(FMath::Max(InProjector.SizeCm.X, UE_SMALL_NUMBER), FMath::Max(InProjector.SizeCm.Y, UE_SMALL_NUMBER), FMath::Max(InProjector.SizeCm.Z, UE_SMALL_NUMBER));
		const FVector3f R = InProjector.Right / Size.X;
		const FVector3f U = InProjector.Up / Size.Y;
		const FVector3f N = InProjector.Normal / Size.Z;
		const FVector3f& C = InProjector.Center;
		FProjectorRows Rows;
		Rows.U = FVector4f(R.X, R.Y, R.Z, 0.5f - FVector3f::DotProduct(C, R));
		Rows.V = FVector4f(-U.X, -U.Y, -U.Z, 0.5f + FVector3f::DotProduct(C, U));
		Rows.Depth = FVector4f(N.X, N.Y, N.Z, -FVector3f::DotProduct(C, N));
		Rows.Normal = InProjector.Normal;
		return Rows;
	}

	TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry> FindOrCreateSkinMask(const UCharacterTattooBuilderSurfaceData* InSurfaceData, int32 InGutterPixels)
	{
		if (!InSurfaceData || !InSurfaceData->HasGeometry())
		{
			return nullptr;
		}
		struct FEntry
		{
			FString Revision;
			int32 Gutter = -1;
			TWeakPtr<const FCharacterTattooBuilderSkinMaskGeometry> Mask;
		};
		static FCriticalSection Mutex;
		static TMap<FObjectKey, FEntry> Cache;
		const FString Revision = InSurfaceData->TopologyRevision.IsEmpty() ? InSurfaceData->Revision : InSurfaceData->TopologyRevision;
		const FObjectKey ObjectKey(InSurfaceData);
		FScopeLock Lock(&Mutex);
		for (auto It = Cache.CreateIterator(); It; ++It)
		{
			if (!It.Value().Mask.IsValid())
			{
				It.RemoveCurrent();
			}
		}
		if (const FEntry* Entry = Cache.Find(ObjectKey))
		{
			if (Entry->Revision == Revision && Entry->Gutter == InGutterPixels)
			{
				if (TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry> Found = Entry->Mask.Pin())
				{
					return Found;
				}
			}
		}
		TSharedPtr<FCharacterTattooBuilderSkinMaskGeometry> Mask = MakeShared<FCharacterTattooBuilderSkinMaskGeometry>();
		Mask->Key = FString::Printf(TEXT("%s|%s"), *InSurfaceData->GetPathName(), *Revision);
		Mask->GutterPixels = InGutterPixels;
		Mask->TargetUVs.Reserve(InSurfaceData->Indices.Num());
		for (const int32 Index : InSurfaceData->Indices)
		{
			Mask->TargetUVs.Add(InSurfaceData->UV0s.IsValidIndex(Index) ? InSurfaceData->UV0s[Index] : FVector2f::ZeroVector);
		}
		Cache.Add(ObjectKey, { Revision, InGutterPixels, Mask });
		return Mask;
	}

	int32 GetSkinMaskGutter(const FCharacterTattooBuilderSurfaceRequest& InSurface)
	{
		int32 Gutter = InSurface.SkinMask ? InSurface.SkinMask->GutterPixels : -1;
		if (Gutter < 0)
		{
			Gutter = InSurface.Transfer.IsSet() ? InSurface.Transfer->GutterPixels : FMath::RoundToInt32(InSurface.Resolution / 256.0);
		}
		return FMath::Clamp(Gutter, 0, 16);
	}

	void SortContributions(const FCharacterTattooBuilderSurfaceRequest& InSurface, TArray<FContribution>& OutContributions)
	{
		struct FKeyed
		{
			int64 Order;
			FContribution Contribution;
		};
		TArray<FKeyed> Keyed;
		Keyed.Reserve(InSurface.Layers.Num() + InSurface.Stamps.Num());
		for (int32 Index = 0; Index < InSurface.Layers.Num(); ++Index)
		{
			const int32 Stack = InSurface.Layers[Index].StackIndex;
			Keyed.Add({ Stack == INDEX_NONE ? Index : Stack, { false, Index } });
		}
		for (int32 Index = 0; Index < InSurface.Stamps.Num(); ++Index)
		{
			const int32 Stack = InSurface.Stamps[Index].StackIndex;
			Keyed.Add({ Stack == INDEX_NONE ? InSurface.Layers.Num() + Index : Stack, { true, Index } });
		}
		Algo::StableSortBy(Keyed, &FKeyed::Order);
		OutContributions.Reset(Keyed.Num());
		for (const FKeyed& Entry : Keyed)
		{
			OutContributions.Add(Entry.Contribution);
		}
	}
}

#undef LOCTEXT_NAMESPACE
