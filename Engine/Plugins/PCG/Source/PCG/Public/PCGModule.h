// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGDataVisualizationRegistry.h"
#include "PCGGraphExecutionRegistry.h"
#include "ChangeTracking/PCGChangeTrackingRegistry.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Data/Registry/PCGDataViewRegistry.h"
#include "Data/Registry/PCGGetDataFunctionRegistry.h"
#include "Hash/PCGObjectHash.h"
#include "Helpers/PCGActorTagRegistry.h"
#include "Metadata/Accessors/PCGAttributeAccessorFactory.h"
#include "Physics/PCGPhysicsRegistry.h"
#include "Utils/PCGLogErrors.h"

#include "ComputeFramework/ComputeSource.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Modules/ModuleInterface.h"
#include "UObject/GCObject.h"

// Logs
PCG_API DECLARE_LOG_CATEGORY_EXTERN(LogPCG, Log, All);

struct FPCGContext;
class IPCGDataVisualization;

namespace PCGEngineShowFlags
{
	static constexpr TCHAR Debug[] = TEXT("PCGDebug");
}

// Stats
DECLARE_STATS_GROUP(TEXT("PCG"), STATGROUP_PCG, STATCAT_Advanced);

LLM_DECLARE_TAG(PCG);

// Delegates
DECLARE_MULTICAST_DELEGATE_TwoParams(FPCGGraphChangedDelegate, UPCGGraph* /*InGraph*/, EPCGChangeType /*ChangeType*/);

class FPCGModule final : public IModuleInterface
#if WITH_EDITOR
	, public FGCObject
#endif
{
public:
	//~ IModuleInterface implementation
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	virtual bool SupportsDynamicReloading() override { return true; }
	//~ End IModuleInterface implementation

#if WITH_EDITOR
	//~ FGCObject implementation
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("FPCGModule"); }
	//~ End FGCObject implementation
#endif

	void PreExit();
	void OnPostInitEngine();

#if WITH_EDITOR
	PCG_API static void SetCPUOnlyExecution(bool bEnabled);
	PCG_API static bool IsCPUOnlyExecution();

	PCG_API static void SetEditorOnlyGeneration(bool bEnabled);
	PCG_API static bool IsEditorOnlyGeneration();

	/** Sets whether user function execution is allowed. */
	PCG_API static void SetUserFunctionExecutionAllowed(bool bAllowed);
	/** Returns whether user function execution is allowed. */
	PCG_API static bool IsUserFunctionExecutionAllowed();

	/** Sets whether user properties may be accessed without property permission filtering. */
	PCG_API static void SetUserPropertyAccessAllowed(bool bAllowed);
	/** Returns whether user properties may be accessed without property permission filtering. */
	PCG_API static bool IsUserPropertyAccessAllowed();

	/** Sets whether actors and components may be created without class permission filtering. */
	PCG_API static void SetUserClassCreationAllowed(bool bAllowed);
	/** Returns whether actors and components may be created without class permission filtering. */
	PCG_API static bool IsUserClassCreationAllowed();

	/** Selects PCG Volume Lite for editor factory placement. Existing volumes retain their component class. */
	PCG_API static void SetUsePCGVolumeLite(bool bEnabled);
	PCG_API static bool ShouldUsePCGVolumeLite();

	/** Returns the PCG plugin base directory, or an empty string if the plugin cannot be found. */
	PCG_API static FString GetPluginBaseDir();
#endif

	PCG_API static FPCGModule& GetPCGModuleChecked();
	PCG_API static FPCGModule* GetPCGModule();

	static const FPCGGetDataFunctionRegistry& ConstGetDataFunctionRegistry() { return GetPCGModuleChecked().GetDataFunctionRegistry; }
	static FPCGGetDataFunctionRegistry& MutableGetDataFunctionRegistry() { return GetPCGModuleChecked().GetDataFunctionRegistry; }

	PCG_API static const FPCGDataTypeRegistry& GetConstDataTypeRegistry();
	PCG_API static FPCGDataTypeRegistry& GetMutableDataTypeRegistry();

	static const FPCGAttributeAccessorFactory& GetConstAttributeAccessorFactory() { return GetPCGModuleChecked().AttributeAccessorFactory; }
	static FPCGAttributeAccessorFactory& GetMutableAttributeAccessorFactory() { return GetPCGModuleChecked().AttributeAccessorFactory; }
	
	static const FPCGGraphExecutionRegistry& GetConstGraphExecutionRegistry() { return GetPCGModuleChecked().GraphExecutionRegistry; }
	static FPCGGraphExecutionRegistry& GetGraphExecutionRegistry() { return GetPCGModuleChecked().GraphExecutionRegistry; }

	static const FPCGDataViewRegistry& GetConstPCGDataViewRegistry() { return GetPCGModuleChecked().DataViewRegistry; }
	static FPCGDataViewRegistry& GetMutablePCGDataViewRegistry() { return GetPCGModuleChecked().DataViewRegistry; }

	static const FPCGChangeTrackingRegistry& GetConstChangeTrackingRegistry() { return GetPCGModuleChecked().ChangeTrackingRegistry; }
	static FPCGChangeTrackingRegistry& GetMutableChangeTrackingRegistry() { return GetPCGModuleChecked().ChangeTrackingRegistry; }

	static const FPCGPhysicsRegistry& GetConstPhysicsRegistry() { return GetPCGModuleChecked().PhysicsRegistry; }
	static FPCGPhysicsRegistry& GetMutablePhysicsRegistry() { return GetPCGModuleChecked().PhysicsRegistry; }

	static const FPCGActorTagRegistry& GetConstActorTagRegistry() { return GetPCGModuleChecked().ActorTagRegistry; }
	static FPCGActorTagRegistry& GetMutableActorTagRegistry() { return GetPCGModuleChecked().ActorTagRegistry; }

#if WITH_EDITOR
	static const FPCGObjectHashFactory& GetConstObjectHashFactory() { return GetPCGModuleChecked().ObjectHashFactory; }
	static FPCGObjectHashFactory& GetMutableObjectHashFactory() { return GetPCGModuleChecked().ObjectHashFactory; }
#endif

	PCG_API static bool IsPCGModuleLoaded();
	
	PCG_API void ExecuteNextTick(TFunction<void()> TickFunction);

#if WITH_EDITOR
	static FPCGGraphChangedDelegate& OnGraphChanged() { return OnGraphChangedDelegate; }

	/** Appends the compute sources shared by all PCG kernels. */
	void GetDefaultKernelSources(TArray<TObjectPtr<UComputeSource>>& OutSources) const;
#endif

private:
	bool Tick(float DeltaTime);
	
#if WITH_EDITOR
	/** Creates the compute sources shared by all PCG kernels. */
	void CreateDefaultKernelSources();
#endif

	FPCGGetDataFunctionRegistry GetDataFunctionRegistry;
	FPCGAttributeAccessorFactory AttributeAccessorFactory;
	FPCGDataTypeRegistry DataTypeRegistry;
	FPCGGraphExecutionRegistry GraphExecutionRegistry;
	FPCGDataViewRegistry DataViewRegistry;
	FPCGChangeTrackingRegistry ChangeTrackingRegistry;
	FPCGPhysicsRegistry PhysicsRegistry;
	FPCGActorTagRegistry ActorTagRegistry;

#if WITH_EDITOR
	FPCGObjectHashFactory ObjectHashFactory;

	TArray<TObjectPtr<UComputeSource>> DefaultKernelSources;
#endif

	FTSTicker::FDelegateHandle	TickDelegateHandle;

	PCG::FLock ExecuteNextTickLock;
	TArray<TFunction<void()>> ExecuteNextTicks;

#if WITH_EDITOR
private:
	void RegisterNativeElementDeterminismTests();
	void DeregisterNativeElementDeterminismTests();

public:
	static const FPCGDataVisualizationRegistry& GetConstPCGDataVisualizationRegistry() { return GetPCGModuleChecked().PCGDataVisualizationRegistry; }
	static FPCGDataVisualizationRegistry& GetMutablePCGDataVisualizationRegistry() { return GetPCGModuleChecked().PCGDataVisualizationRegistry; }

private:
	FPCGDataVisualizationRegistry PCGDataVisualizationRegistry;

	friend class UPCGGraph;
	void NotifyGraphChanged(UPCGGraph* InGraph, EPCGChangeType ChangeType) { OnGraphChangedDelegate.Broadcast(InGraph, ChangeType); }

	static FPCGGraphChangedDelegate OnGraphChangedDelegate;

	bool bIsCPUOnlyExecution = false;
	bool bIsEditorOnlyGeneration = false;
	bool bUserFunctionExecutionAllowed = true;
	bool bUserPropertyAccessAllowed = true;
	bool bUserClassCreationAllowed = true;
	bool bUsePCGVolumeLite = false;
#endif // WITH_EDITOR
};
