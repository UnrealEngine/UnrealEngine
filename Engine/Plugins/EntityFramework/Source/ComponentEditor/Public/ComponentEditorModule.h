// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
