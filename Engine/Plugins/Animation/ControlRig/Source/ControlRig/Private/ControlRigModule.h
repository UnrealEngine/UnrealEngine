// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "IControlRigModule.h"
#include "Materials/Material.h"

class IAssetRegistry;

class FControlRigModule : public IControlRigModule
{
public:
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** IControlRigModule implementation */
	virtual IAssetRegistry* GetAssetRegistry() const override { return AssetRegistry; }

public:
	UMaterial* ManipulatorMaterial;

private:
	FDelegateHandle OnCreateMovieSceneObjectSpawnerHandle;

	// AssetRegistry interface resolved once on the game thread in StartupModule, so off-thread loaders
	// (InjectDynamicImportsFor) can read it without calling into FModuleManager. May be null if the
	// AssetRegistry module was not available at our startup; callers must null-check.
	IAssetRegistry* AssetRegistry = nullptr;

	void RegisterTransformableCustomization() const;
};
