// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModelContextProtocolToolsetRegistryAdapter.h"

#include "Modules/ModuleManager.h"

class FModelContextProtocolEditorModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	FToolsetRegistryToolAdapterManager ToolsetRegistryAdapterManager;
	FDelegateHandle PostEngineInitHandle;
	FDelegateHandle OnRefreshToolsHandle;
	FDelegateHandle OnToolsetRegisteredHandle;
};
