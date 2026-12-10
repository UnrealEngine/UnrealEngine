// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DerivedDataBuildExecutor.h"

#include "DerivedDataBuildLocalExecutor.h"
#include "DerivedDataBuildRemoteExecutor.h"
#include "DerivedDataBuildWorkers.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

namespace UE::DerivedData
{

void DumpBuildExecutorStats()
{
	DumpDerivedDataBuildLocalExecutorStats();
	DumpDerivedDataBuildRemoteExecutorStats();
}

} // UE::DerivedData

namespace UE::DerivedData::Private
{

class FDerivedDataBuildExecutorModule final : public IModuleInterface
{
public:
	void StartupModule() final
	{
		FModuleManager& ModuleManager = FModuleManager::Get();
		ModuleManager.LoadModuleChecked("DerivedDataCache");
		ModuleManager.LoadModuleChecked("Zen");

		if (FParse::Param(FCommandLine::Get(), TEXT("ExecuteBuildsLocally")))
		{
			InitDerivedDataBuildLocalExecutor();
		}
		else
		{
			InitDerivedDataBuildRemoteExecutor();
		}
		InitDerivedDataBuildWorkers();
	}

	void ShutdownModule() final
	{
		ShutdownDerivedDataBuildRemoteExecutor();
		ShutdownDerivedDataBuildLocalExecutor();
		ShutdownDerivedDataBuildWorkers();
	}
};

} // UE::DerivedData::Private

IMPLEMENT_MODULE(UE::DerivedData::Private::FDerivedDataBuildExecutorModule, DerivedDataBuildExecutor);
