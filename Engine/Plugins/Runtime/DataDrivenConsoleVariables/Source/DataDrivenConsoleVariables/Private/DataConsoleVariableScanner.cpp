// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataConsoleVariableScanner.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "DataConsoleVariableAsset.h"
#include "DataConsoleVariableRegistrar.h"
#include "DataDrivenConsoleVariablesLog.h"

namespace DataDrivenConsoleVariables
{
	void SyncAllAssets()
	{
		check(IsInGameThread());

		IAssetRegistry& AssetRegistry = FAssetRegistryModule::GetRegistry();

		TArray<FAssetData> Assets;
		AssetRegistry.GetAssetsByClass(UDataConsoleVariableAsset::StaticClass()->GetClassPathName(), Assets, /*bSearchSubClasses=*/true);

		UE_LOGF(LogDataDrivenConsoleVariables, Log, "Found %d console variable data asset(s) to register.", Assets.Num());

		SyncAssetsByData(Assets);
	}

	void SyncAssetByData(const FAssetData& AssetData)
	{
		check(IsInGameThread());

		if (!AssetData.IsInstanceOf(UDataConsoleVariableAsset::StaticClass()))
		{
			return;
		}

		if (const UDataConsoleVariableAsset* Asset = Cast<UDataConsoleVariableAsset>(AssetData.GetAsset()))
		{
			GDataConsoleVariableRegistrar.SyncAsset(*Asset);
		}
	}

	void SyncAssetsByData(TConstArrayView<FAssetData> AssetDatas)
	{
		check(IsInGameThread());

		TArray<FAssetData> Matching;
		for (const FAssetData& AssetData : AssetDatas)
		{
			if (AssetData.IsInstanceOf(UDataConsoleVariableAsset::StaticClass()))
			{
				Matching.Add(AssetData);
			}
		}

		if (Matching.IsEmpty())
		{
			return;
		}

		// Sort by object path so cross-asset name collisions resolve deterministically ("first registered wins").
		Matching.Sort([](const FAssetData& A, const FAssetData& B)
		{
			return A.GetObjectPathString() < B.GetObjectPathString();
		});

		for (const FAssetData& AssetData : Matching)
		{
			SyncAssetByData(AssetData);
		}
	}

	void UnregisterAssetsByData(TConstArrayView<FAssetData> AssetDatas)
	{
		check(IsInGameThread());

		for (const FAssetData& AssetData : AssetDatas)
		{
			if (AssetData.IsInstanceOf(UDataConsoleVariableAsset::StaticClass()))
			{
				GDataConsoleVariableRegistrar.UnregisterAssetByPath(AssetData.GetSoftObjectPath());
			}
		}
	}
}
