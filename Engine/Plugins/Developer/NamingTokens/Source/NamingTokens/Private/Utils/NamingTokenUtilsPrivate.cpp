// Copyright Epic Games, Inc. All Rights Reserved.

#include "NamingTokenUtilsPrivate.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetDataTagMap.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Misc/PackageName.h"
#include "NamingTokens.h"

void UE::NamingTokens::Utils::Private::ForEachNamingTokensBlueprint(
	const TFunction<void(const FAssetData& AssetData, const FTopLevelAssetPath& ClassObjectPath)>& Function)
{
	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	const IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();
	
	FARFilter Filter;
	Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;
	Filter.bRecursivePaths = true;

	TArray<FAssetData> BlueprintAssets;
	AssetRegistry.GetAssets(Filter, BlueprintAssets);

	TSet<FTopLevelAssetPath> DerivedClassNames;
	AssetRegistry.GetDerivedClassNames({ UNamingTokens::StaticClass()->GetClassPathName() }, {}, DerivedClassNames);
	
	for (const FAssetData& NamingTokenAssetData : BlueprintAssets)
	{
		// Narrow down to only our assets.
		const FAssetDataTagMapSharedView::FFindTagResult Result = NamingTokenAssetData.TagsAndValues.FindTag(TEXT("GeneratedClass"));
		if (Result.IsSet())
		{
			const FString& GeneratedClassPathPtr = Result.GetValue();
			const FTopLevelAssetPath ClassObjectPath(FPackageName::ExportTextPathToObjectPath(*GeneratedClassPathPtr));

			if (DerivedClassNames.Contains(ClassObjectPath))
			{
				Function(NamingTokenAssetData, ClassObjectPath);
			}
		}
	}
}
