// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Optional.h"
#include "Modules/ModuleInterface.h"
#include "ToolsetCore/ToolsetRegistration.h"
#include "Templates/UniquePtr.h"

namespace UE::CaptureManager
{
class FCaptureManagerIngestDispatcher;
}

class FCaptureManagerIngestBlueprintModule : public IModuleInterface
{
public:
	void StartupModule() override;
	void ShutdownModule() override;

	UE::CaptureManager::FCaptureManagerIngestDispatcher& GetDispatcher();

private:
	void OnEnginePreExit();

	TUniquePtr<UE::CaptureManager::FCaptureManagerIngestDispatcher> Dispatcher;

	/** Expose the AICallable functions over MCP while a toolset registrar is loaded. */
	TOptional<UE::Toolset::FToolsetRegistration> ToolsetRegistration;
};
