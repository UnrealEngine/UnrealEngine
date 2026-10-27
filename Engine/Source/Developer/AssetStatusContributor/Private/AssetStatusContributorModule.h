// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "IAssetStatusContributorModule.h"
#include "DefaultAssetStatusContributor.h"

/** Default AssetStatusContributor module. */
class FAssetStatusContributorModule final : public IAssetStatusContributorModule
{
public:
	FAssetStatusContributorModule();

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** Check whether contributor is enabled. */
	virtual bool IsEnabled() const override;

	/** Returns most recently registered contributor that IsValid(). Falls back to DefaultAssetStatusContributor otherwise. */
	virtual IAssetStatusContributor& GetContributor() override;

private:
	void HandleModularFeatureRegistered(const FName& Type, IModularFeature* ModularFeature);

	void HandleModularFeatureUnregistered(const FName& Type, IModularFeature* ModularFeature);

	FDefaultAssetStatusContributor DefaultAssetStatusContributor;

	/** Externally registered contributors in registration order, never including DefaultAssetStatusContributor. */
	TArray<IAssetStatusContributor*> RegisteredContributors;
};
