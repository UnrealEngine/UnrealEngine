// Copyright Epic Games, Inc. All Rights Reserved.

#pragma  once

#include "Modules/ModuleInterface.h"
#include "UObject/TopLevelAssetPath.h"

/**
* The public interface to this module
*/
class FComponentEditorModule : public IModuleInterface
{
public:
	// Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	~FComponentEditorModule();

private:
	FTopLevelAssetPath MeshComponentPath;
	FTopLevelAssetPath ParticleSystemComponentPath;
	FTopLevelAssetPath SoundComponentPath;
	FTopLevelAssetPath DecalComponentPath;

	TArray<FTopLevelAssetPath> RegisteredCustomEditorClassPathNames;
	TArray<FName> RegisteredCustomLayoutClassNames;
};
