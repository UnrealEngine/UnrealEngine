// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "Modules/ModuleInterface.h"
#include "Logging/LogMacros.h"
#include "Templates/UniquePtr.h"

namespace UE::ToolsetRegistry { class FToolsetRegistry; }

//
// FToolsetRegistryModule
//
TOOLSETREGISTRY_API DECLARE_LOG_CATEGORY_EXTERN(LogToolsetRegistry, Log, Log);

class FToolsetRegistryModule : public IModuleInterface
{
public:
	FToolsetRegistryModule();
	~FToolsetRegistryModule();

	// IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	UE::ToolsetRegistry::FToolsetRegistry* GetRegistry();

private:
	TUniquePtr<UE::ToolsetRegistry::FToolsetRegistry> Registry;
};
