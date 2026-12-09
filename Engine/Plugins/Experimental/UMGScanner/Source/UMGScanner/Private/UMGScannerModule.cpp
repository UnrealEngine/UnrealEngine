// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "Modules/ModuleManager.h"
#include "ToolsetCore/ToolsetRegistration.h"
#include "UMGScannerExtensions.h"
#include "UMGScannerSubsystem.h"
#include "UMGScannerUMGContributors.h"

class FUMGScannerModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::UMGScanner::RegisterUMGContributors(ContributorHandles);
		ToolsetRegistration.Emplace(UUMGScannerSubsystem::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		ToolsetRegistration.Reset();
		for (const UE::UMGScanner::FScannerExtensionHandle Handle : ContributorHandles)
		{
			UE::UMGScanner::UnregisterScannerExtension(Handle);
		}
		ContributorHandles.Reset();
	}

private:
	TOptional<UE::Toolset::FToolsetRegistration> ToolsetRegistration;
	TArray<UE::UMGScanner::FScannerExtensionHandle> ContributorHandles;
};

IMPLEMENT_MODULE(FUMGScannerModule, UMGScanner);
