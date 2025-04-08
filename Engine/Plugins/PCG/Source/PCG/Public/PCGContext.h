// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGData.h"
#include "PCGNode.h" // IWYU pragma: keep
#include "PCGGraphExecutionStateInterface.h"
#include "Helpers/PCGAsyncState.h"
#include "Utils/PCGExtraCapture.h"

#include "UObject/GCObject.h"
#include "UObject/GarbageCollection.h"

#include "PCGContext.generated.h"

class UPCGBasePointData;
class UPCGComponent;
class FPCGGraphExecutor;
class UPCGGraphInterface;
class UPCGSettingsInterface;
class UPCGSpatialData;
struct FPCGGetFromCacheParams;
struct FPCGInitializeElementParams;
struct FPCGSettingsOverridableParam;
struct FPCGStack;
struct FPCGStoreInCacheParams;

extern PCG_API TAutoConsoleVariable<bool> CVarPCGEnablePointArrayData;

namespace PCGContextHelpers
{
	template<typename SettingsType>
	const SettingsType* GetInputSettings(const UPCGNode* Node, const FPCGDataCollection& InputData)
	{
		if (Node && Node->GetSettings())
		{
			return Cast<SettingsType>(InputData.GetSettings(Node->GetSettings()));
		}
		else
		{
			return InputData.GetSettings<SettingsType>();
		}
	}
}

UENUM()
enum class EPCGExecutionPhase : uint8
{
		NotExecuted = 0,
		PrepareData,
		Execute,
		PostExecute,
		Done
};

struct FPCGContext;

struct PCG_API FPCGContextHandle : public TSharedFromThis<FPCGContextHandle>
{
public:
	FPCGContextHandle(FPCGContext* InContext)
		: Context(InContext)
	{
	}

	~FPCGContextHandle();

	FPCGContext* GetContext() { return Context; }
private:
	friend struct FPCGContext;
	FPCGContext* Context = nullptr;
};

USTRUCT(BlueprintType)
struct PCG_API FPCGContext
{
	GENERATED_BODY()

	friend class FPCGExecuteBlueprintElement;
	friend class FPCGGraphExecutor;
	friend struct FPCGGraphActiveTask;
	friend struct FPCGGraphTask;

	// Note: We need to explicitly disable warnings on these constructors/operators for clang to be happy with deprecated variables
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FPCGContext() = default;
	FPCGContext(const FPCGContext&) = default;
	FPCGContext(FPCGContext&&) = default;
	FPCGContext& operator=(const FPCGContext&) = default;
	FPCGContext& operator=(FPCGContext&&) = default;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	virtual ~FPCGContext();

	void InitFromParams(const FPCGInitializeElementParams& InParams);

	FPCGDataCollection InputData;
	FPCGDataCollection OutputData;

	TWeakInterfacePtr<IPCGGraphExecutionSource> ExecutionSource = nullptr;

	UE_DEPRECATED(5.6, "Use ExecutionSource instead")
	TWeakObjectPtr<UPCGComponent> SourceComponent = nullptr;

	/** Used to track when data transformations (such as CPU readback) occurred on the input data collection as part of the element prepare data. */
	bool bInputDataModified = false;

	FPCGAsyncState AsyncState;
	FPCGCrc DependenciesCrc;

	// TODO: replace this by a better identification mechanism
	const UPCGNode* Node = nullptr;
	FPCGTaskId TaskId = InvalidPCGTaskId;
	FPCGTaskId CompiledTaskId = InvalidPCGTaskId;
	bool bIsPaused = false;
	TSet<FPCGTaskId> DynamicDependencies;

	EPCGExecutionPhase CurrentPhase = EPCGExecutionPhase::NotExecuted;
	TArray<TPair<FPCGDataCollection, FPCGDataCollection>> CachedInputToOutputInternalResults;

	/** Get the current call stack. */
	const FPCGStack* GetStack() const { return StackHandle.GetStack(); }

	UE_DEPRECATED(5.6, "Access the stack via GetStack()")
	const FPCGStack* Stack = nullptr;

	bool CanExecuteOnlyOnMainThread() const { return bOverrideSettingsOnMainThread; } 

	const UPCGSettingsInterface* GetInputSettingsInterface() const;
	
	// After initializing the context, we can call this method to prepare for parameter override
	// It will create a copy of the original settings if there is indeed a possible override.
	void InitializeSettings(bool bSkipPostLoad = false);

	static bool IsInitializingSettings();

	// If we any any parameter override, it will read from the params and override matching values
	// in the settings copy.
	void OverrideSettings();

	// Returns true if the given property has been overriden
	bool IsValueOverriden(const FName PropertyName);

	// Return the seed, possibly overriden by params, and combined with the source component (if any).
	int GetSeed() const;

	// Allows creating a new object safely inside the execution of a PCG Element, this object will also get tracked properly by the context
	template<class T, typename... Args>
	static T* NewObject_AnyThread(FPCGContext* Context, Args&&... InArgs)
	{
		ensure(Context != nullptr || IsInGameThread());
		return Context ? Context->NewObject_AnyThread_Impl<T>(std::forward<Args>(InArgs)...) : ::NewObject<T>(std::forward<Args>(InArgs)...);
	}

	// Temporary so that we can toggle between UPCGPointData and UPCGPointArrayData with a CVar
	static UPCGBasePointData* NewPointData_AnyThread(FPCGContext* Context);

	bool ContainsAsyncObject(const UObject* InAsyncObject) { return AsyncObjects.Contains(InAsyncObject); }

	// Return the settings casted in the wanted type.
	// If there is any override, those settings will already contains all the overriden values.
	template<typename SettingsType>
	const SettingsType* GetInputSettings() const
	{
		return SettingsWithOverride ? Cast<SettingsType>(SettingsWithOverride) : GetOriginalSettings<SettingsType>();
	}

	FPCGTaskId GetGraphExecutionTaskId() const;

	FString GetTaskName() const;

	UE_DEPRECATED(5.6, "Use GetExecutionSourceName() instead")
	FString GetComponentName() const;

	FString GetExecutionSourceName() const;

	bool ShouldStop() const { return AsyncState.ShouldStop(); }

	AActor* GetTargetActor(const UPCGSpatialData* InSpatialData) const;

	/** Time slicing is not enabled by default. */
	virtual bool TimeSliceIsEnabled() const { return false; }

	/** Is this a context for the compute graph element. */
	virtual bool IsComputeContext() const { return false; }

#if WITH_EDITOR
	/** Log warnings and errors to be displayed on node in graph editor. */
	void LogVisual(ELogVerbosity::Type InVerbosity, const FText& InMessage) const;

	/** True if any issues were logged during last execution. */
	bool HasVisualLogs() const;
#endif // WITH_EDITOR

	/** Gathers references to objects to prevent them from being garbage collected. Extend resources to be collected with AddExtractStructReferencedObjects. */
	// Implementation note: this is NOT the same as a struct using WithAddStructReferencedObjects since we are not holding contexts
	//  in properties in any case. This will be called from the graph executor when needed and is implemented to look like normal reference traversal.
	void AddStructReferencedObjects(FReferenceCollector& Collector);

	virtual void AddExtraStructReferencedObjects(FReferenceCollector& Collector) {}

	/** Caution: most use cases should use GetInputSettings, because they contain the overridden values. Use this one if you really need to get the original pointer. */
	template<typename SettingsType>
	const SettingsType* GetOriginalSettings() const 
	{
		return PCGContextHelpers::GetInputSettings<SettingsType>(Node, InputData);
	}

	// This is not thread safe, make sure it is not called concurrently on the same context
	TWeakPtr<FPCGContextHandle> GetOrCreateHandle()
	{
		if (!Handle)
		{
			Handle = MakeShared<FPCGContextHandle>(this);
		}

		return Handle.ToWeakPtr();
	}

	static void Release(FPCGContext* InContext)
	{
		if(!InContext)
		{
			return;
		}
		
		InContext->GraphExecutor = nullptr;

		if (!InContext->Handle)
		{
			delete InContext;
		}
		else
		{
			// Release the Handle SharedPtr (at this point only captured and pinned Handles can keep the Context alive)
			// The Context will get deleted when the handle gets released
			InContext->Handle = nullptr;
		}
	}

	template <typename ContextType>
	UE_DEPRECATED(5.6, "Use FSharedContext instead")
	static ContextType* GetContextFromHandle(TWeakPtr<FPCGContextHandle> WeakHandle)
	{
		if (TSharedPtr<FPCGContextHandle> SharedHandle = WeakHandle.Pin())
		{
			return (ContextType*)SharedHandle->GetContext();
		}

		return nullptr;
	}

	template <typename ContextType>
	class FSharedContext
	{
	public:
		FSharedContext(TWeakPtr<FPCGContextHandle> WeakHandle)
		{
			SharedHandle = WeakHandle.Pin();
		}
		ContextType* Get() const { return SharedHandle.IsValid() ? (ContextType*)SharedHandle->GetContext() : nullptr; }

	private:
		TSharedPtr<FPCGContextHandle> SharedHandle;
	};

	FPCGTaskId ScheduleGraph(const FPCGScheduleGraphParams& InParams);
	FPCGTaskId ScheduleGeneric(const FPCGScheduleGenericParams& InParams);

	bool GetOutputData(FPCGTaskId InTaskId, FPCGDataCollection& OutData);
	void ClearOutputData(FPCGTaskId InTaskId);

	void StoreInCache(const FPCGStoreInCacheParams& Params, const FPCGDataCollection& InOutput);
	bool GetFromCache(const FPCGGetFromCacheParams& Params, FPCGDataCollection& OutOutput) const;

protected:
	virtual UObject* GetExternalContainerForOverridableParam(const FPCGSettingsOverridableParam& InParam) { return nullptr; }
	virtual void* GetUnsafeExternalContainerForOverridableParam(const FPCGSettingsOverridableParam& InParam) { return nullptr; }
	
	void InitializeGraphExecutor(FPCGContext* InContext);

private:
	template<class T, typename... Args>
	T* NewObject_AnyThread_Impl(Args&&... InArgs)
	{
		if (!IsInGameThread())
		{
			ensure(!AsyncState.bIsRunningOnMainThread);
			T* Object = nullptr;
			{
				FGCScopeGuard Scope;
				Object = ::NewObject<T>(std::forward<Args>(InArgs)...);
			}
			check(Object);
			AsyncObjects.Add(Object);
			return Object;
		}

		return ::NewObject<T>(std::forward<Args>(InArgs)...);
	}

	// Copy of the settings that will be used to apply overrides.
	TObjectPtr<UPCGSettings> SettingsWithOverride = nullptr;

	// List of params that were in effect overriden
	TArray<const FPCGSettingsOverridableParam*> OverriddenParams;

	// If the settings need to be overridden on the main thread (because we have to load objects)
	bool bOverrideSettingsOnMainThread = false;

	// List of objects created by the PCG Elements, we need to track them so we can remove their Async flags when storing results on main thread
	// so that they can be considered as existing on the main thread (and get properly GCed)
	TSet<TObjectPtr<UObject>> AsyncObjects;

	// Lazy initialized shared handle pointer that can be used in lambda captures to test if Context is still valid before accessing it
	TSharedPtr<FPCGContextHandle> Handle;

	// Graph Executor that scheduled the task
	FPCGGraphExecutor* GraphExecutor = nullptr;

	/** Handle for the current call stack. */
	FPCGStackHandle StackHandle;

#if WITH_EDITOR
	friend class PCGUtils::FExtraCapture;
	PCGUtils::FCallTime Timer;
#endif
};
