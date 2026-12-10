// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "IAssetStatusContributor.h"

/**
 * Interface for talking to Status Contributors
 *
 * Expected use is getting the last registered contributor with GetContributor()
 */
class IAssetStatusContributorModule : public IModuleInterface
{
public:

	virtual bool IsEnabled() const = 0;

	virtual IAssetStatusContributor& GetContributor() = 0;

	/** Returns the module instance. */
	static inline IAssetStatusContributorModule& Get()
	{
		static FName AssetStatusContributorModule("AssetStatusContributor");
		return FModuleManager::LoadModuleChecked<IAssetStatusContributorModule>(AssetStatusContributorModule);
	}

	/** Returns the module instance, or null if not loaded. */
	static inline IAssetStatusContributorModule* GetPtr()
	{
		static FName AssetStatusContributorModule("AssetStatusContributor");
		return FModuleManager::GetModulePtr<IAssetStatusContributorModule>(AssetStatusContributorModule);
	}
};
