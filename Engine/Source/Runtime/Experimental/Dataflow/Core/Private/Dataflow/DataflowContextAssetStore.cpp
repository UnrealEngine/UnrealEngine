// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowContextAssetStore.h"

#include "UObject/Package.h"
#include "Misc/Paths.h"

namespace UE::Dataflow
{
	UObject* FContextAssetStore::AddAsset(const FString& AssetPath, const UClass* AssetClass)
	{
		if (AssetClass)
		{
			FStaticConstructObjectParameters Params(AssetClass);
			Params.Outer = GetTransientPackage();
			Params.SetFlags = RF_Public;
			if (TObjectPtr<UObject> NewObject = StaticConstructObject_Internal(Params))
			{
				Assets.Add(AssetPath, NewObject);
				return NewObject;
			}
		}
		return nullptr;
	}

	UObject* FContextAssetStore::CommitAsset(const FString& AssetPath)
	{
		const TObjectPtr<UObject> TransientAsset = Assets.FindRef(AssetPath);
		if (TransientAsset)
		{
			FString UniqueAssetPath{ AssetPath };

			// make sure we have a unique name 
			if (FindPackage(nullptr, *UniqueAssetPath))
			{
				UniqueAssetPath = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(UniqueAssetPath)).ToString();
			}
			// create the corresponding package
			if (UPackage* const NewAssetPackage = CreatePackage(*UniqueAssetPath))
			{
				const FString AssetName = FPaths::GetBaseFilename(UniqueAssetPath);
				if (UObject* ObjectToCommit = DuplicateObject_Internal(TransientAsset->GetClass(), TransientAsset, NewAssetPackage, FName(AssetName)))
				{
					ObjectToCommit->MarkPackageDirty();
					return ObjectToCommit;
				}
			}
		}
		return nullptr;
	}

	void FContextAssetStore::ClearAssets()
	{
		Assets.Reset();
	}

	void FContextAssetStore::AddReferencedObjects(FReferenceCollector& Collector) 
	{ 
		//for (Assets)
		Collector.AddReferencedObjects(Assets);
	}
}