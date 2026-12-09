// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
