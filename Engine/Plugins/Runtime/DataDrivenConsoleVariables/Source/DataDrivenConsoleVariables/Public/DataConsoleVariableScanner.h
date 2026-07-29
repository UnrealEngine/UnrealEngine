// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"

struct FAssetData;
class UDataConsoleVariableAsset;

namespace DataDrivenConsoleVariables
{
	// Loads every UDataConsoleVariableAsset known to the Asset Registry and registers its console variables to FDataConsoleVariableRegistrar.
	// Game thread only.
	DATADRIVENCONSOLEVARIABLES_API void SyncAllAssets();

	// Loads the provided asset and registers its console variables.
	// Does nothing if AssetData is incorrect asset type.
	// Game thread only.
	DATADRIVENCONSOLEVARIABLES_API void SyncAssetByData(const FAssetData& AssetData);

	// Loads and registers every UDataConsoleVariableAsset in the provided asset data, ignoring other asset types.
	// Game thread only.
	DATADRIVENCONSOLEVARIABLES_API void SyncAssetsByData(TConstArrayView<FAssetData> AssetDatas);

	// Unregisters the console variables of every UDataConsoleVariableAsset in the provided asset data, ignoring other
	// asset types. Does not load anything, so it is safe to call for assets whose packages have already been unmounted.
	// Game thread only.
	DATADRIVENCONSOLEVARIABLES_API void UnregisterAssetsByData(TConstArrayView<FAssetData> AssetDatas);
}
