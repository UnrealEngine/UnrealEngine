// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "Containers/Array.h"
#include "Modules/ModuleInterface.h"
#include "Logging/LogMacros.h"
#include "UObject/NameTypes.h"

DECLARE_LOG_CATEGORY_EXTERN(LogToolsetRegistryEditor, Log, Log);

class FToolsetRegistryEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

namespace UE::ToolsetRegistry::Private
{
	// Returns the modules that registered a toolset with AIRuntimeCallable tools, sorted. Modules
	// that register one after this call missed the cook's manifests and are logged as errors.
	TArray<FName> SnapshotRuntimeToolsetModulesForCook();

	// The handler this module installs with SetRuntimeToolsetModuleCallback.
	void OnRuntimeToolsetModuleRegistered(FName ModuleName);
}
