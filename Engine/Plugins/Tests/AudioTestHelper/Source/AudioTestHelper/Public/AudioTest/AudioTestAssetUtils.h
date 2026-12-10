// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// FAutomationEditorCommonUtils is only declared under WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "Tests/AutomationEditorCommon.h"

namespace AudioTest
{
	// Loads the asset at a content-browser package path and casts it to the requested type, returning nullptr if nothing
	// is found there or the asset is not an AssetType. Wraps the editor automation asset lookup so tests can resolve a
	// configured asset path to a typed object in one call.
	template<class AssetType>
	AssetType* GetAssetFromPackagePath(const FString& PackagePath)
	{
		FAssetData AssetData = FAutomationEditorCommonUtils::GetAssetDataFromPackagePath(PackagePath);
		return Cast<AssetType>(AssetData.GetAsset());
	}
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
