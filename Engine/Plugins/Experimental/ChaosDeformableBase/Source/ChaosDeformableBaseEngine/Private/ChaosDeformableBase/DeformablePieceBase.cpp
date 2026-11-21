// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosDeformableBase/DeformablePieceBase.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "PhysicsEngine/PhysicsAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformablePieceBase)

FChaosDeformablePieceBase::FChaosDeformablePieceBase(FName InName, FGuid InAssetGuid, const UPhysicsAsset* InPhysicsAsset, const TArray<TSharedRef<const FManagedArrayCollection>>& InCollections)
	: Name(InName)
	, AssetGuid(InAssetGuid)
	, PhysicsAsset(InPhysicsAsset)
{
	DeepCopyCollections(InCollections);
}

FChaosDeformablePieceBase::FChaosDeformablePieceBase(const FChaosDeformablePieceBase& Other)
	: FChaosDeformablePieceBase(Other.Name, Other.AssetGuid, Other.PhysicsAsset, Other.Collections)
{
}

FChaosDeformablePieceBase& FChaosDeformablePieceBase::operator=(const FChaosDeformablePieceBase& Other)
{
	if (&Other != this)
	{
		Name = Other.Name;
		AssetGuid = Other.AssetGuid;
		PhysicsAsset = Other.PhysicsAsset;
		DeepCopyCollections(Other.Collections);
	}
	return *this;
}

FChaosDeformablePieceBase::~FChaosDeformablePieceBase() = default;

void FChaosDeformablePieceBase::DeepCopyCollections(const TArray<TSharedRef<const FManagedArrayCollection>>& InCollections)
{
	Collections.Reset(InCollections.Num());
	for (const TSharedRef<const FManagedArrayCollection>& Collection : InCollections)
	{
		Collections.Emplace(MakeShared<const FManagedArrayCollection>(*Collection));
	}
}
