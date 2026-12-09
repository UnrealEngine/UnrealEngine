// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModularTestGFPUtils.h"

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestLog.h"
#include "GameFeaturesSubsystem.h"
#include "GameFeaturesSubsystemSettings.h"
#include "Interfaces/IPluginManager.h"
#include "Algo/TopologicalSort.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

EModularTestGFPResolveResult ResolveGFPURL(const FString& PluginName, FString& OutPluginURL)
{
	const UGameFeaturesSubsystemSettings& GFPSettings = *GetDefault<UGameFeaturesSubsystemSettings>();

	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
	if (!Plugin.IsValid())
	{
		UE_LOGF(LogModularTest, Warning, "[ResolveGFP] Could not find plugin '%ls' in IPluginManager", *PluginName);
		return EModularTestGFPResolveResult::PluginNotFound;
	}

	const FString DescFile = IFileManager::Get().ConvertToRelativePath(*Plugin->GetDescriptorFileName());
	if (!GFPSettings.IsValidGameFeaturePlugin(DescFile))
	{
		UE_LOGF(LogModularTest, Display, "[ResolveGFP] '%ls': not a valid GFP (path: %ls)", *PluginName, *DescFile);
		return EModularTestGFPResolveResult::NotAGameFeaturePlugin;
	}

	FString URL = UGameFeaturesSubsystem::GetPluginURL_FileProtocol(DescFile);
	FString DisallowedReason;
	if (!UGameFeaturesSubsystem::Get().IsPluginAllowed(URL, &DisallowedReason))
	{
		UE_LOGF(LogModularTest, Display, "[ResolveGFP] '%ls': not allowed (%ls)", *PluginName, *DisallowedReason);
		return EModularTestGFPResolveResult::NotAllowed;
	}

	OutPluginURL = MoveTemp(URL);
	return EModularTestGFPResolveResult::Success;
}

TArray<FString> BuildGFPDependencySet(const FString& PluginURL)
{
	const UGameFeaturesSubsystemSettings& GFPSettings = *GetDefault<UGameFeaturesSubsystemSettings>();

	FString RootName = FPaths::GetBaseFilename(PluginURL);

	TMap<FString, FString> NameToURL;
	TMap<FString, TArray<FString>> DepGraph;

	TArray<FString> WorkStack;
	WorkStack.Push(RootName);

	while (WorkStack.Num() > 0)
	{
		FString Current = WorkStack.Pop();
		if (NameToURL.Contains(Current))
		{
			continue;
		}

		TSharedPtr<IPlugin> CurPlugin = IPluginManager::Get().FindPlugin(Current);
		if (!CurPlugin.IsValid())
		{
			UE_LOGF(LogModularTest, Verbose, "[BuildGFPDeps] '%ls': not found - skipping", *Current);
			continue;
		}

		const FString DescFile = IFileManager::Get().ConvertToRelativePath(*CurPlugin->GetDescriptorFileName());
		if (!GFPSettings.IsValidGameFeaturePlugin(DescFile))
		{
			UE_LOGF(LogModularTest, Verbose, "[BuildGFPDeps] '%ls': not a valid GFP - skipping", *Current);
			continue;
		}

		FString URL = UGameFeaturesSubsystem::GetPluginURL_FileProtocol(DescFile);
		if (!UGameFeaturesSubsystem::Get().IsPluginAllowed(URL))
		{
			UE_LOGF(LogModularTest, Verbose, "[BuildGFPDeps] '%ls': not allowed - skipping", *Current);
			continue;
		}

		NameToURL.Add(Current, URL);
		DepGraph.FindOrAdd(Current);

		for (const FPluginReferenceDescriptor& DepRef : CurPlugin->GetDescriptor().Plugins)
		{
			if (DepRef.bEnabled)
			{
				WorkStack.Push(DepRef.Name);
				DepGraph.FindOrAdd(Current).Add(DepRef.Name);
			}
		}
	}

	TArray<FString> SortedNames;
	NameToURL.GetKeys(SortedNames);
	TArray<FString> OriginalOrder = SortedNames;

	if (!Algo::TopologicalSort(SortedNames,
		[&DepGraph](const FString& Name) -> const TArray<FString>&
		{
			static const TArray<FString> Empty;
			const TArray<FString>* Deps = DepGraph.Find(Name);
			return Deps ? *Deps : Empty;
		}))
	{
		UE_LOGF(LogModularTest, Error, "[BuildGFPDeps] Circular dependency detected for '%ls' - using discovery order", *RootName);
		SortedNames = MoveTemp(OriginalOrder);
	}

	TArray<FString> DepURLs;
	for (const FString& Name : SortedNames)
	{
		if (const FString* URL = NameToURL.Find(Name))
		{
			DepURLs.Add(*URL);
		}
	}

	return DepURLs;
}

#endif // WITH_MODULAR_TEST_RUNNER
