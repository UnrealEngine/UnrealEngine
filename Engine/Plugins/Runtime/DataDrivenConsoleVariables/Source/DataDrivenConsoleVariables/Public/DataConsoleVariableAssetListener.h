// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/UnrealTemplate.h"

struct FAssetData;

// Keeps FDataConsoleVariableRegistrar in sync with the UDataConsoleVariableAssets known to the Asset Registry.
// Game thread only.
class DATADRIVENCONSOLEVARIABLES_API FDataConsoleVariableAssetListener : FNoncopyable
{
public:
	~FDataConsoleVariableAssetListener();

	// Registers everything the Asset Registry already knows about, deferring until its initial scan completes, and starts tracking assets added or removed after that.
	void Start();

	// Stops tracking. Leaves already-registered console variables in place. Use FDataConsoleVariableRegistrar to unregister them.
	void Stop();

private:
	void OnAssetRegistryFilesLoaded();
	void OnAssetsAdded(TConstArrayView<FAssetData> AssetDatas);
	void OnAssetsRemoved(TConstArrayView<FAssetData> AssetDatas);

	FDelegateHandle FilesLoadedHandle;
	FDelegateHandle AssetsAddedHandle;
	FDelegateHandle AssetsRemovedHandle;
};
