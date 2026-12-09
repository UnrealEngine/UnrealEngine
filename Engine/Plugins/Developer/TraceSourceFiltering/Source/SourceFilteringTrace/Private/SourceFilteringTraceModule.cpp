// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SourceFilteringTraceModule.h"
#include "AssetRegistry/AssetData.h"
#include "Engine/Blueprint.h"
#include "HAL/LowLevelMemTracker.h"
#include "Modules/ModuleManager.h"
#include "Misc/PackageName.h"
#include "UObject/UObjectIterator.h"
#include "Blueprint/BlueprintSupport.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"

#include "DataSourceFilterSet.h"
#include "SourceFilterTrace.h"
#include "TraceWorldFiltering.h"
#include "TraceSourceFiltering.h"

#if WITH_EDITOR
#include "Kismet2/KismetEditorUtilities.h"
#endif // WITH_EDITOR

void FSourceFilteringTraceModule::TraceFilterClasses()
{
	SCOPED_BOOT_TIMING("Trace_SourceFilterClasses");
	LLM_SCOPE_BYNAME("Debug/Profiling");

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));

	// Only on-disk assets: including in-memory assets would gather the tags of every loaded object, and loaded filter
	// classes are traced by the loop over all classes below anyway.
	TArray<FAssetData> Filters;
	FARFilter Filter;
	Filter.TagsAndValues.Add(FBlueprintTags::NativeParentClassPath, FObjectPropertyBase::GetExportPath(UDataSourceFilter::StaticClass()));
	Filter.bIncludeOnlyOnDiskAssets = true;
	AssetRegistryModule.Get().GetAssets(Filter, Filters);

	for (const FAssetData& AssetData : Filters)
	{
		FAssetDataTagMapSharedView::FFindTagResult GeneratedClassPathPtr = AssetData.TagsAndValues.FindTag(TEXT("GeneratedClass"));
		if (GeneratedClassPathPtr.IsSet())
		{
			const FString BPClassObjectPath = FPackageName::ExportTextPathToObjectPath(GeneratedClassPathPtr.GetValue());
			const FString BPClassName = FPackageName::ObjectPathToObjectName(BPClassObjectPath);

			UClass* ChildClass = StaticLoadClass(UDataSourceFilter::StaticClass(), nullptr, *BPClassObjectPath);
			TRACE_FILTER_CLASS(ChildClass);
		}
	}

	for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
	{
		if (ClassIt->IsChildOf(UDataSourceFilter::StaticClass()))
		{
			if (UClass* FilterClass = *ClassIt)
			{
				if (FilterClass != UDataSourceFilter::StaticClass() && FilterClass != UDataSourceFilterSet::StaticClass())
				{
					TRACE_FILTER_CLASS(FilterClass);
				}
			}
		}
	}
}
#if WITH_EDITOR
void FSourceFilteringTraceModule::HandleNewFilterBlueprintCreated(UBlueprint* InBlueprint)
{
	TraceFilterClasses();
}
#endif // WITH_EDITOR

void FSourceFilteringTraceModule::StartupModule()
{
#if SOURCE_FILTER_TRACE_ENABLED
	LLM_SCOPE_BYNAME("Debug/Profiling");
	FTraceWorldFiltering::Initialize();
	FTraceSourceFiltering::Initialize();

#if WITH_EDITOR
	// Add callback to trace out Filter Classes once the Asset Registry has finished loading 
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	AssetRegistryModule.Get().OnFilesLoaded().AddRaw(this, &FSourceFilteringTraceModule::TraceFilterClasses);

	// Add callback to trace out Filter Classes when a new UDataSourceFilter-based Blueprint has been created 
	FKismetEditorUtilities::RegisterOnBlueprintCreatedCallback(this, UDataSourceFilter::StaticClass(), FKismetEditorUtilities::FOnBlueprintCreated::CreateRaw(this, &FSourceFilteringTraceModule::HandleNewFilterBlueprintCreated));

	TraceFilterClasses();
#endif // WITH_EDITOR	
#endif // SOURCE_FILTER_TRACE_ENABLED
}

void FSourceFilteringTraceModule::ShutdownModule()
{
#if SOURCE_FILTER_TRACE_ENABLED

#if WITH_EDITOR
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->OnFilesLoaded().RemoveAll(this);
	}

	FKismetEditorUtilities::UnregisterAutoBlueprintNodeCreation(this);
#endif // WITH_EDITOR
	FTraceWorldFiltering::Destroy();
#endif // SOURCE_FILTER_TRACE_ENABLED
}


IMPLEMENT_MODULE(FSourceFilteringTraceModule, SourceFilteringTrace);
