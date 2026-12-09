// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/EngineTypes.h"
#include "Misc/Optional.h"
#include "Subsystems/WorldSubsystem.h"

#include "ObjectTrackingTrace.h"

#include "ObjectTrackingTraceSubsystem.generated.h"

class AActor;
class UWorld;

/**
 * Per-world trace backend behind FObjectTrackingTrace
 */
UCLASS()
class UObjectTrackingTraceSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin UWorldSubsystem Interface.
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~ End UWorldSubsystem Interface.

#if UE_TRACE_OBJECT_TRACKING_ENABLED
	//~ Begin USubsystem Interface.
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem Interface.

	// Tracked-object API used by FObjectTrackingTrace.
	void RegisterObject(uint64 InObjectId, FStringView InName, FStringView InCategory);
	void UpdateObjectLocation(uint64 InObjectId, const FVector& InLocation);
	void UnregisterObject(uint64 InObjectId);
	void RecordObjectEvent(uint64 InObjectId, FStringView InEventName, const FVector& InLocation);

	void RecordActorEvent(AActor* InActor, FStringView InEventName, const TOptional<FVector> InLocation);

	void SetObjectProperty(uint64 InObjectId, FStringView InKey, FStringView InValue);
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

private:

	UFUNCTION()
	void OnAutoTrackedActorEndPlay(AActor* InActor, EEndPlayReason::Type InEndPlayReason);

#if UE_TRACE_OBJECT_TRACKING_ENABLED
	void TraceWorldInfo();
	void TraceObjectDescription(uint64 InObjectId, FStringView InName, FStringView InCategory);

	// Emits an ObjectUpdate for the given position.
	void TraceObjectLocation(uint64 InObjectId, const FVector& InLocation);

	void TraceObjectProperty(uint64 InObjectId, FStringView InKey, FStringView InValue);

	// Schedule an async task to emit identities from the game thread.
	void ScheduleEmitIdentities();

	// Sends all this world's and known objects' identities to the trace.
	void EmitIdentities();

	// Bound to FTraceAuxiliary::OnClosed (fires on a trace worker thread when a connection is torn down).
	void OnConnectionClosed();

	// Bound to the channel-toggled delegate (fires on an arbitrary thread).
	void OnChannelToggled(bool bEnabled);

	// Schedule an async task to signal world end from the game thread.
	void ScheduleWorldEnd();

	// Emits a WorldEnd if a WorldInfo was previously sent
	void TraceWorldEnd();

	uint64 WorldId = 0;

	// Cached at Initialize so the identity data can be pushed without re-reading the UWorld.
	FString CachedMapName;
	uint8 CachedNetMode = 0;
	bool bWorldInfoTraced = false;

	// Description of a tracked object
	struct FTrackedObjectDescription
	{
		FString Name;
		FString Category;

		// Last position pushed for this object, cached so it can be re-emitted on a new connection.
		TOptional<FVector> LastKnownLocation;
	};

	// All tracked objects and their descriptions. Maintained on the game thread regardless of channel
	// state, so identities can be re-emitted when the channel turns on or a new connection is established.
	TMap<uint64, FTrackedObjectDescription> KnownObjects;

	struct FTrackedObjectProperty
	{
		FString Key;
		FString Value;
	};

	// Last traced properties per object, to only trace changes and to re-emit them on a new connection. Few keys per object,
	// searched linearly with a case-sensitive compare to match how Insights distinguishes keys.
	// Kept separately from KnownObjects because properties can be set before the object is registered (e.g. by gameplay
	// code reacting to a spawn before the actor tracker sees it). Dropped on UnregisterObject, like Insights does on deactivation.
	// Unlike KnownObjects, only maintained while the channel is on (emptied when it turns off) so properties cost nothing otherwise.
	TMap<uint64, TArray<FTrackedObjectProperty>> ObjectProperties;

	// Subscriptions driving (re-)push and flush: a new trace connection, a closed connection, and the channel
	// toggling on/off.
	FDelegateHandle OnConnectionHandle;
	FDelegateHandle OnClosedHandle;
	FDelegateHandle OnChannelToggledHandle;
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED
};
