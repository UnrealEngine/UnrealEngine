// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestConfigRegistry.h"

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestLog.h"
#include "Dom/JsonObject.h"
#include "HAL/ThreadHeartBeat.h"
#include "Interfaces/IPluginManager.h"
#include "Modules/ModuleManager.h"

namespace ModularTestDiscovery::Private
{
	TOptional<FModularTestConfig> ParseTestConfigFromPlugin(const FString& PluginName);
}

FModularTestConfigRegistry& FModularTestConfigRegistry::Get()
{
	static FModularTestConfigRegistry Instance;
	return Instance;
}

FModularTestConfigRegistry::~FModularTestConfigRegistry()
{
	UnhookPluginManager();
}

void FModularTestConfigRegistry::EnsureBuilt()
{
	check(IsInGameThread());

	if (bBuilt || bBuilding)
	{
		return;
	}

	// Building disk-reads + JSON-parses every discovered plugin descriptor; on a cooked client that is a multi-hundred-ms game-thread stall, and registry setup is not frame-paced.
	FSlowHeartBeatScope SuspendHeartBeat;
	FDisableHitchDetectorScope SuspendGameThreadHitch;

	do
	{
		bInvalidateRequested = false;
		bBuilding = true;
		HookPluginManager();
		RebuildIndexes();
		bBuilding = false;
	}
	while (bInvalidateRequested);

	bBuilt = true;

	int32 TotalEntries = 0;
	for (const TPair<FString, FModularTestConfig>& Pair : ByParent)
	{
		TotalEntries += Pair.Value.Entries.Num();
	}

	UE_LOGF(LogModularTest, Display, "[ModularTestConfig] Loaded %d config(s), %d entries.", ByParent.Num(), TotalEntries);
}

void FModularTestConfigRegistry::Invalidate()
{
	check(IsInGameThread());

	if (bBuilding)
	{
		bInvalidateRequested = true;
		return;
	}

	bBuilt = false;
	ByParent.Reset();
}

void FModularTestConfigRegistry::RebuildIndexes()
{
	ByParent.Reset();

	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		TOptional<FModularTestConfig> ConfigOpt = ModularTestDiscovery::Private::ParseTestConfigFromPlugin(Plugin->GetName());
		if (!ConfigOpt.IsSet())
		{
			continue;
		}

		ByParent.Add(Plugin->GetName(), MoveTemp(ConfigOpt.GetValue()));
	}
}

void FModularTestConfigRegistry::HookPluginManager()
{
	if (bPluginHooksActive)
	{
		return;
	}

	IPluginManager& PluginManager = IPluginManager::Get();
	PluginManager.OnNewPluginCreated().AddRaw(this, &FModularTestConfigRegistry::OnPluginEvent);
	PluginManager.OnPluginEdited().AddRaw(this, &FModularTestConfigRegistry::OnPluginEvent);

	// A plugin mounted after startup fires neither of the above; game feature mounts only broadcast this one.
	PluginManager.OnNewPluginMounted().AddRaw(this, &FModularTestConfigRegistry::OnPluginEvent);

	bPluginHooksActive = true;
}

void FModularTestConfigRegistry::UnhookPluginManager()
{
	if (!bPluginHooksActive)
	{
		return;
	}

	if (!FModuleManager::Get().IsModuleLoaded(TEXT("Projects")))
	{
		bPluginHooksActive = false;
		return;
	}

	IPluginManager& PluginManager = IPluginManager::Get();
	PluginManager.OnNewPluginCreated().RemoveAll(this);
	PluginManager.OnPluginEdited().RemoveAll(this);
	PluginManager.OnNewPluginMounted().RemoveAll(this);

	bPluginHooksActive = false;
}

void FModularTestConfigRegistry::OnPluginEvent(IPlugin& Plugin)
{
#if WITH_EDITOR
	const TSharedPtr<FJsonObject>& DescriptorJson = Plugin.GetDescriptorJson();
	const bool bHasTestConfig = DescriptorJson.IsValid() && DescriptorJson->HasField(TEXT("TestConfig"));
	if (!bHasTestConfig && !ByParent.Contains(Plugin.GetName()))
	{
		return;
	}
#endif

	Invalidate();
}

const FModularTestConfig* FModularTestConfigRegistry::FindByParentPlugin(const FString& ParentName)
{
	EnsureBuilt();
	return ByParent.Find(ParentName);
}

const TMap<FString, FModularTestConfig>& FModularTestConfigRegistry::AllByParent()
{
	EnsureBuilt();
	return ByParent;
}

#endif // WITH_MODULAR_TEST_RUNNER
