// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Modules/ModuleManager.h"
#include "UMGScannerCommonUIContributors.h"
#include "UMGScannerExtensions.h"

class FUMGScannerCommonUIModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::UMGScanner::CommonUI::RegisterContributors(Handles);
	}

	virtual void ShutdownModule() override
	{
		for (const UE::UMGScanner::FScannerExtensionHandle Handle : Handles)
		{
			UE::UMGScanner::UnregisterScannerExtension(Handle);
		}
		Handles.Reset();
	}

private:
	TArray<UE::UMGScanner::FScannerExtensionHandle> Handles;
};

IMPLEMENT_MODULE(FUMGScannerCommonUIModule, UMGScannerCommonUI);
