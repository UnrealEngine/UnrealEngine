// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "CsvProfilerToolset.h"
#include "GpuProfilerToolset.h"
#include "StatsToolset.h"

#define LOCTEXT_NAMESPACE "FPerfToolsetModule"

class FPerfToolsetModule : public IModuleInterface
{
	void StartupModule()
	{
		UToolsetRegistry::RegisterToolsetClass(UCsvProfilerToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UStatsToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UGpuProfilerToolset::StaticClass());
		UToolsetRegistry::EnableCookedRuntimeSupport(TEXT("PerfToolset"));
	}

	void ShutdownModule()
	{
		UToolsetRegistry::UnregisterToolsetClass(UGpuProfilerToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UStatsToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UCsvProfilerToolset::StaticClass());
	}
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FPerfToolsetModule, PerfToolset)
