// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataConsoleVariableAssetListener.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "DataConsoleVariableScanner.h"
#include "Modules/ModuleManager.h"

FDataConsoleVariableAssetListener::~FDataConsoleVariableAssetListener()
{
	if (FilesLoadedHandle.IsValid() || AssetsAddedHandle.IsValid() || AssetsRemovedHandle.IsValid())
	{
		Stop();
	}
}

void FDataConsoleVariableAssetListener::Start()
{
	check(IsInGameThread());

	IAssetRegistry& AssetRegistry = FAssetRegistryModule::GetRegistry();

	if (AssetRegistry.IsLoadingAssets())
	{
		FilesLoadedHandle = AssetRegistry.OnFilesLoaded().AddRaw(this, &FDataConsoleVariableAssetListener::OnAssetRegistryFilesLoaded);
	}
	else
	{
		DataDrivenConsoleVariables::SyncAllAssets();
	}

	AssetsAddedHandle = AssetRegistry.OnAssetsAdded().AddRaw(this, &FDataConsoleVariableAssetListener::OnAssetsAdded);
	AssetsRemovedHandle = AssetRegistry.OnAssetsRemoved().AddRaw(this, &FDataConsoleVariableAssetListener::OnAssetsRemoved);
}

void FDataConsoleVariableAssetListener::Stop()
{
	check(IsInGameThread());

	if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
	{
		IAssetRegistry& AssetRegistry = AssetRegistryModule->Get();
		AssetRegistry.OnFilesLoaded().Remove(FilesLoadedHandle);
		AssetRegistry.OnAssetsAdded().Remove(AssetsAddedHandle);
		AssetRegistry.OnAssetsRemoved().Remove(AssetsRemovedHandle);
	}

	FilesLoadedHandle.Reset();
	AssetsAddedHandle.Reset();
	AssetsRemovedHandle.Reset();
}

void FDataConsoleVariableAssetListener::OnAssetRegistryFilesLoaded()
{
	if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
	{
		AssetRegistryModule->Get().OnFilesLoaded().Remove(FilesLoadedHandle);
	}
	FilesLoadedHandle.Reset();

	DataDrivenConsoleVariables::SyncAllAssets();
}

void FDataConsoleVariableAssetListener::OnAssetsAdded(TConstArrayView<FAssetData> AssetDatas)
{
	// Everything found by the initial scan is picked up in one pass once the scan completes.
	if (const IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		if (AssetRegistry->IsLoadingAssets())
		{
			return;
		}
	}

	DataDrivenConsoleVariables::SyncAssetsByData(AssetDatas);
}

void FDataConsoleVariableAssetListener::OnAssetsRemoved(TConstArrayView<FAssetData> AssetDatas)
{
	DataDrivenConsoleVariables::UnregisterAssetsByData(AssetDatas);
}
