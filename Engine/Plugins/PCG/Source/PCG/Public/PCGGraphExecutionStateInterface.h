// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGSettings.h"
#include "Utils/PCGExtraCapture.h"

#include "CoreMinimal.h"
#include "Misc/SpinLock.h"
#include "UObject/Interface.h"

#include "PCGGraphExecutionStateInterface.generated.h"

class IPCGBaseSubsystem;
class FPCGGraphExecutionInspection;
class IPCGGraphExecutionSource;
class UPCGData;
class UPCGGraph;
class UPCGGraphInstance;

namespace PCGUtils
{
	class FExtraCapture;
}

using FPCGDynamicTrackingPriority = uint64;

/**
* Interface returned by a IPCGGraphExecutionSource that is queried / updated during execution of a PCG Graph.
*/
class IPCGGraphExecutionState
{
public:
	virtual ~IPCGGraphExecutionState() = default;

	/** Returns a UPCGData representation of the ExecutionState. */
	virtual UPCGData* GetSelfData() const = 0;

	/** Returns a Seed for graph execution. */
	virtual int32 GetSeed() const = 0;

	/** Returns a Debug name that can be used for logging. */
	virtual FString GetDebugName() const = 0;

	/** Returns a World, can be null */
	virtual UWorld* GetWorld() const = 0;

	/** Returns true if the ExecutionState has network authority */
	virtual bool HasAuthority() const = 0;

	/** Returns a Transform if the ExecutionState is a spatial one. */
	virtual FTransform GetTransform() const = 0;

	/** Returns the ExecutionState bounds if the ExecutionState is a spatial one. */
	virtual FBox GetBounds() const = 0;

	/** Returns the UPCGGraph this ExecutionState is executing. */
	virtual UPCGGraph* GetGraph() const = 0;

	/** Returns the UPCGGrahInstance this ExecutionState is executing. */
	virtual UPCGGraphInstance* GetGraphInstance() const = 0;

	/** Cancel execution of this ExecutionState. */
	virtual void Cancel() = 0;

	/** Notify ExecutionState that its execution is being aborted */
	virtual void OnGraphExecutionAborted(bool bQuiet = false, bool bCleanupUnusedResources = true) = 0;

	/** Indicates if the current source is generating */
	virtual bool IsGenerating() const = 0;

	/** Returns the subsystem associated with this source. By default, it will return the UPCGSubsystem if the source has a world, otherwise, the EditorSubsystem (in editor only, obviously). */
	PCG_API virtual IPCGBaseSubsystem* GetSubsystem() const;

#if WITH_EDITOR

	/** Returns the FExtraCapture object for this ExecutionState */
	virtual const PCGUtils::FExtraCapture& GetExtraCapture() const = 0;

	virtual PCGUtils::FExtraCapture& GetExtraCapture() = 0;

	/** Returns the FPCGGraphExecutionInspection object for this ExecutionState */
	virtual const FPCGGraphExecutionInspection& GetInspection() const = 0;

	virtual FPCGGraphExecutionInspection& GetInspection() = 0;

	/** Get an execution priority */
	PCG_API virtual FPCGDynamicTrackingPriority GetDynamicTrackingPriority() const;

	/** Register tracking dependencies, so ExecutionState can be updated when they change */
	virtual void RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling) = 0;

	/** Register multiple tracking dependencies, so ExecutionState can be updated when they change */
	virtual void RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings) = 0;

	/** Indicates if the current source is waiting for a refresh */
	virtual bool IsRefreshInProgress() const = 0;

#endif
};

UINTERFACE(BlueprintType, MinimalAPI)
class UPCGGraphExecutionSource : public UInterface
{
	GENERATED_UINTERFACE_BODY()
};

/**
* Interface used by the FPCGGraphExecutor to get an IPCGGraphExecutionState used to query/update execution.
*/
class IPCGGraphExecutionSource
{
	GENERATED_IINTERFACE_BODY()

public:
	virtual IPCGGraphExecutionState& GetExecutionState() = 0;
	virtual const IPCGGraphExecutionState& GetExecutionState() const = 0;
};

USTRUCT()
struct FPCGSoftGraphExecutionSource
{
	GENERATED_BODY()

	FPCGSoftGraphExecutionSource() = default;
	PCG_API explicit FPCGSoftGraphExecutionSource(const TSoftObjectPtr<UObject>& InSoftObjectPtr);
	PCG_API FPCGSoftGraphExecutionSource(IPCGGraphExecutionSource* InSource);
	PCG_API FPCGSoftGraphExecutionSource(const IPCGGraphExecutionSource* InSource);

	// Need the copy/move constructor/assignment because of the lock.
	PCG_API FPCGSoftGraphExecutionSource(const FPCGSoftGraphExecutionSource& Other);
	PCG_API FPCGSoftGraphExecutionSource(FPCGSoftGraphExecutionSource&& Other);
	PCG_API FPCGSoftGraphExecutionSource& operator=(const FPCGSoftGraphExecutionSource& Other);
	PCG_API FPCGSoftGraphExecutionSource& operator=(FPCGSoftGraphExecutionSource&& Other);

	/** Can assign an execution source. Will reset the cached weak pointer. */
	PCG_API FPCGSoftGraphExecutionSource& operator=(const IPCGGraphExecutionSource* InSource);

	/** De-reference the weak pointer if it is valid, otherwise will resolve the soft pointer and update the cached weak. Threadsafe. */
	PCG_API IPCGGraphExecutionSource* Get() const;

	/** Resolve the soft pointer as a UObject. */
	PCG_API UObject* GetObject() const;

	/** Reset the soft pointer to null and invalidate the cached weak. */
	PCG_API void Reset();
	
	bool IsValid() const { return Get() != nullptr; }
	
	IPCGGraphExecutionSource* operator->() const { return Get(); }

	PCG_API bool operator==(const FPCGSoftGraphExecutionSource& Other) const;

	PCG_API friend int32 GetTypeHash(const FPCGSoftGraphExecutionSource& This);
	
private:
	UPROPERTY()
	TSoftObjectPtr<UObject> SoftObjectPtr;

	mutable UE::FSpinLock SpinLock;
	mutable TWeakInterfacePtr<IPCGGraphExecutionSource> CachedWeakPtr;
};
