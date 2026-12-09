// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectTrackingTraceSubsystem.h"

#if UE_TRACE_OBJECT_TRACKING_ENABLED

#include "Async/Async.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Hash/xxhash.h"
#include "Misc/PackageName.h"
#include "ObjectTrace.h"
#include "ObjectTrackingChannel.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Trace/Trace.inl"
#include "UObject/Package.h"

#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

#include UE_INLINE_GENERATED_CPP_BY_NAME(ObjectTrackingTraceSubsystem)

#if UE_TRACE_OBJECT_TRACKING_ENABLED

namespace UE::ObjectTrackingTrace
{
	// Simple counter to give each world in this session a unique Id
	static uint64 GObjectTrackingWorldInstanceCounter = 0;
}

// World begins
UE_TRACE_EVENT_BEGIN(ObjectTracking, WorldInfo, NoSync)
	UE_TRACE_EVENT_FIELD(uint64, WorldId)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, MapName)
	UE_TRACE_EVENT_FIELD(uint8, NetMode)
UE_TRACE_EVENT_END()

// World tear down
UE_TRACE_EVENT_BEGIN(ObjectTracking, WorldEnd)
	UE_TRACE_EVENT_FIELD(uint64, WorldId)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
UE_TRACE_EVENT_END()

// Describes an object to track
UE_TRACE_EVENT_BEGIN(ObjectTracking, ObjectDescription, NoSync)
	UE_TRACE_EVENT_FIELD(uint64, ObjectId)
	UE_TRACE_EVENT_FIELD(uint64, WorldId)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Name)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Category)
UE_TRACE_EVENT_END()

// Represents a position update for that ObjectId
UE_TRACE_EVENT_BEGIN(ObjectTracking, ObjectUpdate)
	UE_TRACE_EVENT_FIELD(uint64, ObjectId)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, WorldId)
	UE_TRACE_EVENT_FIELD(double[], Location)
UE_TRACE_EVENT_END()

// Named Event associated with an object
UE_TRACE_EVENT_BEGIN(ObjectTracking, ObjectEvent)
	UE_TRACE_EVENT_FIELD(uint64, ObjectId)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, WorldId)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, EventName)
	UE_TRACE_EVENT_FIELD(double[], Location)
UE_TRACE_EVENT_END()

// End of an object's lifetime
UE_TRACE_EVENT_BEGIN(ObjectTracking, ObjectDeactivation)
	UE_TRACE_EVENT_FIELD(uint64, ObjectId)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, WorldId)
UE_TRACE_EVENT_END()

// New value of an object's property, which holds until the next ObjectProperty with the same Key. An empty Value clears it.
UE_TRACE_EVENT_BEGIN(ObjectTracking, ObjectProperty)
	UE_TRACE_EVENT_FIELD(uint64, ObjectId)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, WorldId)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Key)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Value)
UE_TRACE_EVENT_END()

#endif // UE_TRACE_OBJECT_TRACKING_ENABLED

////////////////////////////////////////////////////////////////////////////////////////////////////
// UObjectTrackingTraceSubsystem
////////////////////////////////////////////////////////////////////////////////////////////////////

void UObjectTrackingTraceSubsystem::OnAutoTrackedActorEndPlay(AActor* InActor, EEndPlayReason::Type InEndPlayReason)
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	if (!InActor)
	{
		return;
	}

	UnregisterObject(FObjectTrace::GetObjectId(InActor));
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED
}

bool UObjectTrackingTraceSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	const UWorld* World = Cast<UWorld>(Outer);
	if (!World)
	{
		return false;
	}

	if (FPackageName::IsTempPackage(World->GetPackage()->GetName()))
	{
		return false;
	}

	// Always create for eligible worlds (including dedicated servers) so tracing can be toggled on at runtime.
	// The subsystem remains cheap while the channel is not tracing.
	return Super::ShouldCreateSubsystem(Outer);
#else
	return false;
#endif
}

bool UObjectTrackingTraceSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

#if UE_TRACE_OBJECT_TRACKING_ENABLED

void UObjectTrackingTraceSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	const UWorld* World = GetWorld();
	CachedMapName = World->GetMapName();
	CachedNetMode = static_cast<uint8>(World->GetNetMode());
	const uint64 InstanceId = UE::ObjectTrackingTrace::GObjectTrackingWorldInstanceCounter++;

	FXxHash64Builder Builder;
	Builder.Update(*CachedMapName, CachedMapName.Len() * sizeof(TCHAR));
	Builder.Update(&InstanceId, sizeof(InstanceId));
	WorldId = Builder.Finalize().Hash;

	OnConnectionHandle = FTraceAuxiliary::OnConnection.AddUObject(this, &UObjectTrackingTraceSubsystem::ScheduleEmitIdentities);
	OnChannelToggledHandle = UE::ObjectTrackingTrace::GOnObjectTrackingChannelToggled.AddUObject(this, &UObjectTrackingTraceSubsystem::OnChannelToggled);

	// A closed connection ends this session's stream.
	OnClosedHandle = FTraceAuxiliary::OnClosed.AddUObject(this, &UObjectTrackingTraceSubsystem::OnConnectionClosed);
}

void UObjectTrackingTraceSubsystem::Deinitialize()
{
	FTraceAuxiliary::OnConnection.Remove(OnConnectionHandle);
	OnConnectionHandle.Reset();
	FTraceAuxiliary::OnClosed.Remove(OnClosedHandle);
	OnClosedHandle.Reset();
	UE::ObjectTrackingTrace::GOnObjectTrackingChannelToggled.Remove(OnChannelToggledHandle);
	OnChannelToggledHandle.Reset();

	// Close the world.
	TraceWorldEnd();

	Super::Deinitialize();
}

void UObjectTrackingTraceSubsystem::TraceWorldInfo()
{
	if (bWorldInfoTraced)
	{
		return; // Already traced.
	}

	const uint64 Cycle = FPlatformTime::Cycles64();

	UE_TRACE_LOG(ObjectTracking, WorldInfo, ObjectTrackingChannel)
		<< WorldInfo.WorldId(WorldId)
		<< WorldInfo.Cycle(Cycle)
		<< WorldInfo.MapName(*CachedMapName, CachedMapName.Len())
		<< WorldInfo.NetMode(CachedNetMode);

	bWorldInfoTraced = true;

	UE_LOGF(LogObjectTracking, Log, "ObjectTracking: channel active, emitted WorldInfo (WorldId=0x%llX, Map=%ls).", WorldId, *CachedMapName);
}

void UObjectTrackingTraceSubsystem::RegisterObject(uint64 InObjectId, FStringView InName, FStringView InCategory)
{
	check(IsInGameThread());

	// Track the identity regardless of channel state so it can be (re-)emitted when the channel turns on
	// or a new connection is established.
	FTrackedObjectDescription* Existing = KnownObjects.Find(InObjectId);
	const bool bNewObject = (Existing == nullptr);

	if (bNewObject)
	{
		KnownObjects.Add(InObjectId, FTrackedObjectDescription{ FString(InName), FString(InCategory) });
	}
	else if (!InName.Equals(Existing->Name) || !InCategory.Equals(Existing->Category))
	{
		// Name or category changed, re-emit this object with the new description.
		Existing->Name = FString(InName);
		Existing->Category = FString(InCategory);
	}
	else
	{
		// Object was already registered with this description. Nothing to emit
		return;
	}

 	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(ObjectTrackingChannel))
	{
		TraceWorldInfo();
		TraceObjectDescription(InObjectId, InName, InCategory);

		UE_LOGF(LogObjectTracking, Verbose, "ObjectTracking: %ls object Id=0x%llX name='%.*ls' category='%.*ls'.",
			bNewObject ? TEXT("registered") : TEXT("updated"),
			InObjectId, InName.Len(), InName.GetData(), InCategory.Len(), InCategory.GetData());
	}
}

void UObjectTrackingTraceSubsystem::TraceObjectDescription(uint64 InObjectId, FStringView InName, FStringView InCategory)
{
	UE_TRACE_LOG(ObjectTracking, ObjectDescription, ObjectTrackingChannel)
		<< ObjectDescription.ObjectId(InObjectId)
		<< ObjectDescription.WorldId(WorldId)
		<< ObjectDescription.Name(InName.GetData(), InName.Len())
		<< ObjectDescription.Category(InCategory.GetData(), InCategory.Len());
}

void UObjectTrackingTraceSubsystem::ScheduleEmitIdentities()
{
	// Schedule EmitIdentities on the GameThread since ScheduleEmitIdentities can be called from any thread.
	TWeakObjectPtr<UObjectTrackingTraceSubsystem> WeakThis(this);
	AsyncTask(ENamedThreads::GameThread, [WeakThis]()
	{
		if (UObjectTrackingTraceSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->EmitIdentities();
		}
	});
}

void UObjectTrackingTraceSubsystem::EmitIdentities()
{
	check(IsInGameThread());

	if (!UE_TRACE_CHANNELEXPR_IS_ENABLED(ObjectTrackingChannel))
	{
		return;
	}

	bWorldInfoTraced = false; // Make sure to re-emit the world on connect/toggle
	TraceWorldInfo();

	for (const TPair<uint64, FTrackedObjectDescription>& Pair : KnownObjects)
	{
		TraceObjectDescription(Pair.Key, Pair.Value.Name, Pair.Value.Category);

		if (Pair.Value.LastKnownLocation.IsSet())
		{
			TraceObjectLocation(Pair.Key, Pair.Value.LastKnownLocation.GetValue());
		}
	}

	// A new connection while the channel stays on (e.g. Trace.Send to another destination) would otherwise miss every state
	// set before it connected. Empty when the channel was just enabled.
	for (const TPair<uint64, TArray<FTrackedObjectProperty>>& ObjectPair : ObjectProperties)
	{
		for (const FTrackedObjectProperty& Property : ObjectPair.Value)
		{
			TraceObjectProperty(ObjectPair.Key, Property.Key, Property.Value);
		}
	}
}

void UObjectTrackingTraceSubsystem::OnConnectionClosed()
{
	// Set bWorldInfoTraced to false on the GameThread to avoid race conditions.
	TWeakObjectPtr<UObjectTrackingTraceSubsystem> WeakThis(this);
	AsyncTask(ENamedThreads::GameThread, [WeakThis]()
	{
		if (UObjectTrackingTraceSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->bWorldInfoTraced = false;
		}
	});
}

void UObjectTrackingTraceSubsystem::OnChannelToggled(bool bEnabled)
{
	// Fires on whichever thread toggled the channel; both branches marshal to the game thread.
	if (bEnabled)
	{
		// Emit world + object identities
		ScheduleEmitIdentities();
	}
	else
	{
		// Close the world to indicate that the channel was turned off and objects should stop drawing.
		ScheduleWorldEnd();
	}
}

void UObjectTrackingTraceSubsystem::ScheduleWorldEnd()
{
	// WorldEnd must be emitted from the game thread to avoid races on bWorldInfoTraced
	TWeakObjectPtr<UObjectTrackingTraceSubsystem> WeakThis(this);
	AsyncTask(ENamedThreads::GameThread, [WeakThis]()
	{
		if (UObjectTrackingTraceSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->TraceWorldEnd();

			// Property changes are not tracked while the channel is off (the macros skip the calls), so these values would go
			// stale. Insights ends every property of this world at the WorldEnd: both sides agree they are unknown until set again.
			Subsystem->ObjectProperties.Empty();
		}
	});
}

void UObjectTrackingTraceSubsystem::TraceWorldEnd()
{
	check(IsInGameThread());

	if (!bWorldInfoTraced)
	{
		return;
	}

	// WorldEnd can mean the world is unloading, or the channel has been disabled.
	// Needs to emit even if the channel is disabled because once we get the OnToggle
	// callback, the channel is already disabled.

	const uint64 Cycle = FPlatformTime::Cycles64();
	UE_TRACE_LOG(ObjectTracking, WorldEnd, true)
		<< WorldEnd.WorldId(WorldId)
		<< WorldEnd.Cycle(Cycle);

	bWorldInfoTraced = false;
}

void UObjectTrackingTraceSubsystem::TraceObjectLocation(uint64 InObjectId, const FVector& InLocation)
{
	const uint64 Cycle = FPlatformTime::Cycles64();
	const double LocationData[3] = { InLocation.X, InLocation.Y, InLocation.Z };

	UE_TRACE_LOG(ObjectTracking, ObjectUpdate, ObjectTrackingChannel)
		<< ObjectUpdate.ObjectId(InObjectId)
		<< ObjectUpdate.Cycle(Cycle)
		<< ObjectUpdate.WorldId(WorldId)
		<< ObjectUpdate.Location(LocationData, 3);
}

void UObjectTrackingTraceSubsystem::UpdateObjectLocation(uint64 InObjectId, const FVector& InLocation)
{
	check(IsInGameThread());

	if (FTrackedObjectDescription* Known = KnownObjects.Find(InObjectId))
	{
		// Remember the last known location so it can be re-emitted on channel enabled/OnConnect
		Known->LastKnownLocation = InLocation;
	}

	if (!UE_TRACE_CHANNELEXPR_IS_ENABLED(ObjectTrackingChannel))
	{
		return;
	}

	TraceWorldInfo();
	TraceObjectLocation(InObjectId, InLocation);
}

void UObjectTrackingTraceSubsystem::UnregisterObject(uint64 InObjectId)
{
	check(IsInGameThread());

	const bool bWasKnown = KnownObjects.Remove(InObjectId) > 0;

	// No need to trace the clears: Insights ends the object's properties on deactivation. Unknown objects aren't drawn.
	ObjectProperties.Remove(InObjectId);

	if (bWasKnown && UE_TRACE_CHANNELEXPR_IS_ENABLED(ObjectTrackingChannel))
	{
		const uint64 Cycle = FPlatformTime::Cycles64();
		UE_TRACE_LOG(ObjectTracking, ObjectDeactivation, ObjectTrackingChannel)
			<< ObjectDeactivation.ObjectId(InObjectId)
			<< ObjectDeactivation.Cycle(Cycle)
			<< ObjectDeactivation.WorldId(WorldId);
	}
}

void UObjectTrackingTraceSubsystem::RecordObjectEvent(uint64 InObjectId, FStringView InEventName, const FVector& InLocation)
{
	if (!UE_TRACE_CHANNELEXPR_IS_ENABLED(ObjectTrackingChannel))
	{
		return;
	}

	check(IsInGameThread());

	TraceWorldInfo();

	const uint64 Cycle = FPlatformTime::Cycles64();
	const double LocationData[3] = { InLocation.X, InLocation.Y, InLocation.Z };

	UE_TRACE_LOG(ObjectTracking, ObjectEvent, ObjectTrackingChannel)
		<< ObjectEvent.ObjectId(InObjectId)
		<< ObjectEvent.Cycle(Cycle)
		<< ObjectEvent.WorldId(WorldId)
		<< ObjectEvent.EventName(InEventName.GetData(), InEventName.Len())
		<< ObjectEvent.Location(LocationData, 3);

	UE_LOGF(LogObjectTracking, VeryVerbose, "ObjectTracking: event '%.*ls' for object Id=0x%llX at (%f, %f, %f).",
		InEventName.Len(), InEventName.GetData(), InObjectId, InLocation.X, InLocation.Y, InLocation.Z);
}

void UObjectTrackingTraceSubsystem::RecordActorEvent(AActor* InActor, FStringView InEventName, const TOptional<FVector> InLocation)
{
	if (!InActor || !UE_TRACE_CHANNELEXPR_IS_ENABLED(ObjectTrackingChannel))
	{
		return;
	}

	check(IsInGameThread());

	const uint64 ObjectId = FObjectTrace::GetObjectId(InActor);

	if (!KnownObjects.Contains(ObjectId))
	{
		// This Actor wasn't previously registered. Auto register it.
		FString ClassName = InActor->GetClass()->GetName();

		RegisterObject(ObjectId, InActor->GetName(), ClassName);

		// Listen to the Actor's EndPlay for automatic deregistration
		InActor->OnEndPlay.AddUniqueDynamic(this, &UObjectTrackingTraceSubsystem::OnAutoTrackedActorEndPlay);
	}

	// Update the object's own location too so it's accurate when visualizing the event.
	const FVector ActorLocation = InActor->GetActorLocation();
	UpdateObjectLocation(ObjectId, ActorLocation);
	RecordObjectEvent(ObjectId, InEventName, InLocation.IsSet() ? InLocation.GetValue() : ActorLocation);
}

void UObjectTrackingTraceSubsystem::TraceObjectProperty(uint64 InObjectId, FStringView InKey, FStringView InValue)
{
	const uint64 Cycle = FPlatformTime::Cycles64();
	UE_TRACE_LOG(ObjectTracking, ObjectProperty, ObjectTrackingChannel)
		<< ObjectProperty.ObjectId(InObjectId)
		<< ObjectProperty.Cycle(Cycle)
		<< ObjectProperty.WorldId(WorldId)
		<< ObjectProperty.Key(InKey.GetData(), InKey.Len())
		<< ObjectProperty.Value(InValue.GetData(), InValue.Len());
}

void UObjectTrackingTraceSubsystem::SetObjectProperty(uint64 InObjectId, FStringView InKey, FStringView InValue)
{
	if (InKey.IsEmpty() || !UE_TRACE_CHANNELEXPR_IS_ENABLED(ObjectTrackingChannel))
	{
		return;
	}

	check(IsInGameThread());

	auto MatchesKey = [InKey](const FTrackedObjectProperty& Candidate) { return InKey.Equals(Candidate.Key, ESearchCase::CaseSensitive); };

	if (InValue.IsEmpty())
	{
		TArray<FTrackedObjectProperty>* Properties = ObjectProperties.Find(InObjectId);
		if (!Properties || Properties->RemoveAllSwap(MatchesKey) == 0)
		{
			return; // Wasn't set, nothing to clear
		}
		if (Properties->IsEmpty())
		{
			ObjectProperties.Remove(InObjectId);
		}
	}
	else
	{
		TArray<FTrackedObjectProperty>& Properties = ObjectProperties.FindOrAdd(InObjectId);
		if (FTrackedObjectProperty* Existing = Properties.FindByPredicate(MatchesKey))
		{
			if (InValue.Equals(Existing->Value, ESearchCase::CaseSensitive))
			{
				return; // Unchanged, nothing to emit
			}
			Existing->Value = FString(InValue);
		}
		else
		{
			Properties.Add(FTrackedObjectProperty{ FString(InKey), FString(InValue) });
		}
	}

	TraceWorldInfo();
	TraceObjectProperty(InObjectId, InKey, InValue);
	UE_LOGF(LogObjectTracking, VeryVerbose, "ObjectTracking: property '%.*ls'='%.*ls' for object Id=0x%llX.",
		InKey.Len(), InKey.GetData(), InValue.Len(), InValue.GetData(), InObjectId);
}

#endif // UE_TRACE_OBJECT_TRACKING_ENABLED
