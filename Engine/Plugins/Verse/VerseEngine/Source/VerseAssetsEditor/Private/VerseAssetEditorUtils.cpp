// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseAssetEditorUtils.h"

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "UObject/Class.h"
#include "UObject/OverridableManager.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectHash.h"
#include "VerseString.h"

namespace UE::VerseAssetsEditor
{
	UClass* GetVerseAssetBaseClass(UClass* DeclaredClass)
	{
		return verse::asset::StaticClass()->IsChildOf(DeclaredClass) ? verse::asset::StaticClass() : DeclaredClass;
	}

	void ExpandVerseAssetBaseClasses(TConstArrayView<TObjectKey<UClass>> BaseClasses, TArray<UClass*>& OutAllClasses)
	{
		for (const TObjectKey<UClass>& ClassKey : BaseClasses)
		{
			if (UClass* BaseClass = ClassKey.ResolveObjectPtr())
			{
				GetDerivedClasses(BaseClass, OutAllClasses);
				OutAllClasses.Add(BaseClass);
			}
		}
	}

	TMap<FString, TObjectKey<UClass>> MakeAssetPathToVerseClassMap(TConstArrayView<UClass*> VerseAssetClasses)
	{
		// TODO: Replace with a verse side util that takes an asset path and returns a verse type if possible
		TMap<FString, TObjectKey<UClass>> AssetPathToVerseClass;
		for (UClass* VerseAssetClass : VerseAssetClasses)
		{
			verse::asset* AssetClassCDO = VerseAssetClass->GetDefaultObject<verse::asset>();

			FString AssetPath;
			// Workaround for current material behavior not syncing MaterialPath with the lower level verse::asset::AssetForEditor at time of init
			if (verse::material* MaterialClassCDO = Cast<verse::material>(AssetClassCDO))
			{
				AssetPath = VerseStringToFString(MaterialClassCDO->MaterialPath.Get());
			}
			else
			{
				AssetPath = AssetClassCDO->GetSoftObjectPtr().ToString();
			}

			if (!AssetPath.IsEmpty())
			{
				AssetPathToVerseClass.Add(MoveTemp(AssetPath), VerseAssetClass);
			}
		}
		return AssetPathToVerseClass;
	}

	UClass* FindVerseAssetClass(
		const FAssetData& AssetData,
		TConstArrayView<TObjectKey<UClass>> BaseClasses,
		const TMap<FString, TObjectKey<UClass>>& AssetPathToVerseClass)
	{
		// We need to check the class of the selected asset and all its base classes against the accepted Verse types
		if (const TObjectKey<UClass>* FoundAssetClass = AssetPathToVerseClass.Find(AssetData.GetSoftObjectPath().ToString()))
		{
			return FoundAssetClass->ResolveObjectPtr();
		}

		for (const TObjectKey<UClass>& ClassKey : BaseClasses)
		{
			UClass* VerseAssetBaseClass = ClassKey.ResolveObjectPtr();
			if (VerseAssetBaseClass
				&& VerseAssetBaseClass->GetDefaultObject<verse::asset>()->IsAssetDataSupported(AssetData))
			{
				return VerseAssetBaseClass;
			}
		}
		return nullptr;
	}

	UClass* FindVerseAssetClass(const FAssetData& AssetData, UClass* DeclaredClass)
	{
		const TArray<TObjectKey<UClass>> BaseClasses = { GetVerseAssetBaseClass(DeclaredClass) };
		TArray<UClass*> AllClasses;
		ExpandVerseAssetBaseClasses(BaseClasses, AllClasses);
		return FindVerseAssetClass(AssetData, BaseClasses, MakeAssetPathToVerseClassMap(AllClasses));
	}

	UVerseAssetPtr* NewVerseAsset(
		UObject* Outer,
		const UClass* VerseAssetClass,
		const FAssetData& AssetData,
		TFunctionRef<void(UVerseAssetPtr&)> Initialize)
	{
		// A fresh wrapper per target keeps it a local subobject rather than a cross-prefab reference.
		UVerseAssetPtr* Asset = NewObject<UVerseAssetPtr>(Outer, VerseAssetClass, NAME_None, Outer->GetMaskedFlags(RF_PropagateToSubObjects));
		Initialize(*Asset);

		// Always populate the asset path: a verse::material subclass CDO doesn't carry it (see the MaterialPath workaround
		// in MakeAssetPathToVerseClassMap), so a bare NewObject would commit a wrapper the editor renders as None.
		Asset->SetFromAsset(AssetData);

		if (FOverridableManager::Get().IsEnabled(Asset))
		{
			FOverridableManager::Get().OverrideAllObjectProperties(Asset);
		}
		return Asset;
	}

	UVerseAssetPtr* NewVerseAsset(UObject* Outer, const UClass* VerseAssetClass, const FAssetData& AssetData)
	{
		return NewVerseAsset(Outer, VerseAssetClass, AssetData, [](UVerseAssetPtr&) {});
	}
}
