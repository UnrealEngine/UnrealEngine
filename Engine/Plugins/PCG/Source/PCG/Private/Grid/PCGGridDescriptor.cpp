// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Grid/PCGGridDescriptor.h"

#include "Algo/Transform.h"
#include "Misc/StringBuilder.h"
#include "Serialization/ArchiveCrc32.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/DataLayer/DataLayerManager.h"
#include "WorldPartition/HLOD/HLODLayer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGGridDescriptor)

namespace PCGGridDescriptor
{
	void Serialize(FArchive& Ar, const TArray<TSoftObjectPtr<UDataLayerAsset>>& InDataLayerAssets, TSoftObjectPtr<UHLODLayer> InHLODLayer, FName InRuntimeGrid)
	{
		// Retain the legacy serialization when no runtime grid is assigned so existing descriptor hashes and partition actor names do not change.
		// Could probably promote this to an object version we make further additions to the descriptor in the future.
		const bool bLegacyHash = InRuntimeGrid.IsNone();

		if (!bLegacyHash)
		{
			// MIN_int32 cannot be a valid serialized FString length, distinguishing this format from the legacy string sequence.
			int32 RuntimeGridFormatMarker = MIN_int32;
			int32 DataLayerCount = InDataLayerAssets.Num();
			Ar << RuntimeGridFormatMarker << DataLayerCount;
		}

		for (const TSoftObjectPtr<UDataLayerAsset>& DataLayerAsset : InDataLayerAssets)
		{
			FString DataLayerAssetString = DataLayerAsset.ToString();
			Ar << DataLayerAssetString;
		}

		if (!InHLODLayer.IsNull())
		{
			FString HLODAssetString = InHLODLayer.ToString();
			Ar << HLODAssetString;
		}
		else if (!bLegacyHash)
		{
			bool bHasHLODLayer = false;
			Ar << bHasHLODLayer;
		}

		if (!bLegacyHash)
		{
			// FName equality ignores case; actor names and hashes must do the same across editor sessions.
			FString RuntimeGridString = InRuntimeGrid.ToString().ToLower();
			Ar << RuntimeGridString;
		}
	}
}

bool FPCGGridDescriptor::operator==(const FPCGGridDescriptor& Other) const
{
	// We can always compare RuntimeHash (it will be 0 in non game worlds)
	if (GridSize == Other.GridSize && bIs2DGrid == Other.bIs2DGrid && bIsRuntime == Other.bIsRuntime && RuntimeHash == Other.RuntimeHash && GridOffset == Other.GridOffset)
	{
#if WITH_EDITORONLY_DATA
		return DataLayerAssets == Other.DataLayerAssets && HLODLayer == Other.HLODLayer && RuntimeGrid == Other.RuntimeGrid;
#else
		return true;
#endif
	}

	return false;
}

uint32 FPCGGridDescriptor::ComputeHash() const
{
	// Initialize Archive with RuntimeHash, in Editor worlds this value will be 0 and the editor only properties will be hashed instead
	FArchiveCrc32 Ar(RuntimeHash);
	FPCGGridDescriptor* NonConstThis = const_cast<FPCGGridDescriptor*>(this);

	Ar << NonConstThis->GridSize << NonConstThis->bIs2DGrid << NonConstThis->bIsRuntime << NonConstThis->GridOffset;

#if WITH_EDITORONLY_DATA	
	// Hashing of Editor only properties
	PCGGridDescriptor::Serialize(Ar, DataLayerAssets, HLODLayer, RuntimeGrid);
#endif

	return Ar.GetCrc();
}

#if WITH_EDITOR
uint32 FPCGGridDescriptor::GetRuntimeHash() const
{
	if (DataLayerAssets.IsEmpty() && RuntimeGrid.IsNone())
	{
		return 0;
	}

	FArchiveCrc32 Ar;
	PCGGridDescriptor::Serialize(Ar, DataLayerAssets, HLODLayer, RuntimeGrid);
	return Ar.GetCrc();
}

FPCGGridDescriptor& FPCGGridDescriptor::SetDataLayerAssets(const TArray<TSoftObjectPtr<UDataLayerAsset>>& InDataLayerAssets)
{
	check(!Hash.IsSet());
	DataLayerAssets = InDataLayerAssets;
	DataLayerAssets.Sort([](const TSoftObjectPtr<UDataLayerAsset>& A, const TSoftObjectPtr<UDataLayerAsset>& B) { return A.ToString() < B.ToString(); });
	return *this;
}

FPCGGridDescriptor& FPCGGridDescriptor::SetDataLayerAssets(const TArray<const UDataLayerAsset*>& InDataLayerAssets)
{
	TArray<TSoftObjectPtr<UDataLayerAsset>> DataLayerAssetPtrs;
	Algo::Transform(InDataLayerAssets, DataLayerAssetPtrs, [](const UDataLayerAsset* DataLayerAsset) { return TSoftObjectPtr<UDataLayerAsset>(const_cast<UDataLayerAsset*>(DataLayerAsset)); });
	return SetDataLayerAssets(DataLayerAssetPtrs);
}

void FPCGGridDescriptor::GetDataLayerAssets(TArray<TSoftObjectPtr<UDataLayerAsset>>& OutDataLayerAssets, const UExternalDataLayerAsset*& OutExternalDataLayerAsset) const
{
	OutDataLayerAssets.Empty();
	OutExternalDataLayerAsset = nullptr;

	for (const TSoftObjectPtr<UDataLayerAsset>& DataLayerAssetPtr : DataLayerAssets)
	{
		if (UDataLayerAsset* ResolvedAsset = DataLayerAssetPtr.Get())
		{
			if (UExternalDataLayerAsset* ExternalDataLayerAsset = Cast<UExternalDataLayerAsset>(ResolvedAsset))
			{
				check(!OutExternalDataLayerAsset);
				OutExternalDataLayerAsset = ExternalDataLayerAsset;
			}
			else
			{
				OutDataLayerAssets.Add(DataLayerAssetPtr);
			}
		}
	}
}
#endif // WITH_EDITOR

FString FPCGGridDescriptor::GetPartitionActorName(const FIntVector& GridCoords) const
{
	TStringBuilderWithBuffer<TCHAR, NAME_SIZE> ActorNameBuilder;

	if (IsRuntime())
	{
		ActorNameBuilder += TEXT("PCGRuntimePartitionGridActor_");
	}
	else
	{
		ActorNameBuilder += TEXT("PCGPartitionGridActor_");
	}

	ActorNameBuilder += FString::Printf(TEXT("%d_"), GetGridSize());

	if (Is2DGrid())
	{
		ActorNameBuilder += FString::Printf(TEXT("%d_%d"), GridCoords.X, GridCoords.Y);
	}
	else
	{
		ActorNameBuilder += FString::Printf(TEXT("%d_%d_%d"), GridCoords.X, GridCoords.Y, GridCoords.Z);
	}

#if WITH_EDITORONLY_DATA
	// Distinguish output targeting different data layers, HLOD layers or runtime grids.
	{
		FArchiveCrc32 Ar;
		PCGGridDescriptor::Serialize(Ar, DataLayerAssets, HLODLayer, RuntimeGrid);
		
		uint32 NameHash = Ar.GetCrc();
		if (NameHash != 0)
		{
			ActorNameBuilder += FString::Printf(TEXT("_%X"), NameHash);
		}
	}
#endif

	if (!GridOffset.IsZero())
	{
		ActorNameBuilder += FString::Printf(TEXT("_O%X"), GetTypeHash(GetGridOffset()));
	}

	return ActorNameBuilder.ToString();
}

bool FPCGGridCellDescriptor::operator==(const FPCGGridCellDescriptor& InOther) const
{
	return Descriptor == InOther.Descriptor && GridCoords == InOther.GridCoords;
}

uint32 GetTypeHash(const FPCGGridCellDescriptor& In)
{
	return HashCombine(GetTypeHash(In.Descriptor), GetTypeHash(In.GridCoords));
}
