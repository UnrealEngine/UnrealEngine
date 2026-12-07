// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Stats/Stats.h"
#include "Tasks/Pipe.h"
#include "Templates/UniquePtr.h"

RL5MODULE_API DECLARE_LOG_CATEGORY_EXTERN(LogRL5, Log, All);

// Shown by the console command "stat RigLogic5".
DECLARE_STATS_GROUP(TEXT("RigLogic5"), STATGROUP_RigLogic5, STATCAT_Advanced);

class IConsoleObject;
class IDNA3ImageExtension;

class FRL5Module : public IModuleInterface
{
public:
	FRL5Module();
	virtual ~FRL5Module();
	// Registers the image extension and the console command a.RigLogic5.ListResidencies, and gives the console
	// variables URL5Settings' values.
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	virtual bool SupportsDynamicReloading() override;

	// The loaded module's pipe of the releases a residency hands to a worker; empty when the module ends.
	RL5MODULE_API static UE::Tasks::FPipe& GetReleasePipe();

private:
	// Registered with FDNA3Module from StartupModule to ShutdownModule.
	TUniquePtr<IDNA3ImageExtension> ImageExtension;
	IConsoleObject* ListResidenciesCommand = nullptr;
	UE::Tasks::FPipe ReleasePipe{TEXT("RL5ResidencyRelease")};
};
