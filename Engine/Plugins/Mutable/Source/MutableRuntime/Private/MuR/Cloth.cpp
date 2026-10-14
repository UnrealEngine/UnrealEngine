// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/Cloth.h"
	

namespace UE::Mutable::Private
{
	bool FCloth::operator==(const FCloth& Other) const
	{
		return 
			ClothingAssetId == Other.ClothingAssetId &&
			Data == Other.Data && 
			AssetLODIndex == Other.AssetLODIndex;
	}


	int32 FCloth::GetDataSize() const
	{
		return Data.GetAllocatedSize();
	}


	void FCloth::Serialise(FOutputArchive& Ar) const
	{
		Ar << AssetLODIndex;
		Ar << Data;
		// Ar << ClothingAssetId; // Serialized in the OP Args.
	}


	void FCloth::Unserialise(FInputArchive& Ar)
	{
		Ar >> AssetLODIndex;
		Ar >> Data;
	}


	bool FCloth::IsValid() const
	{
		return (ClothingAssetId != PASSTHROUGH_ID_INVALID || ClothingAsset.IsValid()) && AssetLODIndex >= 0;
	}
}

