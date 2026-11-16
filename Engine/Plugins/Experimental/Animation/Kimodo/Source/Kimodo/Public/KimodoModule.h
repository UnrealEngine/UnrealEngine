// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Modules/ModuleManager.h"

// Log category for the Kimodo plugin.
KIMODO_API DECLARE_LOG_CATEGORY_EXTERN(LogKimodo, Log, All);

class FKimodoModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
#if WITH_DEV_AUTOMATION_TESTS
	void HandleGenerationTestsComplete(const FString& Section);
#endif
};
