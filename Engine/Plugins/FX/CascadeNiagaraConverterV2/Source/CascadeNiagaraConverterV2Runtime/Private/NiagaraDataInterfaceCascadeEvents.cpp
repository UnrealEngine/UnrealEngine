// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraDataInterfaceCascadeEvents.h"

#include "Algo/BinarySearch.h"
#include "HAL/CriticalSection.h"
#include "Math/RandomStream.h"
#include "Misc/LargeWorldRenderPosition.h"
#include "Misc/ScopeLock.h"
#include "NiagaraCommon.h"
#include "NiagaraCompileHashVisitor.h"
#include "NiagaraDataInterfaceUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraEmitterInstanceImpl.h"
#include "NiagaraGPUSystemTick.h"
#include "NiagaraGpuComputeDispatchInterface.h"
#include "NiagaraScript.h"
#include "NiagaraShaderParametersBuilder.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraTypes.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraDataInterfaceCascadeEvents)

#define LOCTEXT_NAMESPACE "NiagaraDataInterfaceCascadeEvents"

DEFINE_LOG_CATEGORY_STATIC(LogNiagaraCascadeEvents, Log, All);

namespace NiagaraDataInterfaceCascadeEventsPrivate
{
	static const TCHAR* TemplateShaderFile = TEXT("/Plugin/FX/CascadeNiagaraConverterV2/Private/NiagaraDataInterfaceCascadeEventsTemplate.ush");

	static const FName WriteEventName(TEXT("WriteEvent"));
	static const FName GetEventSpawnName(TEXT("GetEventSpawn"));
	static const FName GetEventKillName(TEXT("GetEventKill"));

	// Render thread snapshots kept per system instance, for ticks queued before the GPU dispatches them.
	static constexpr int32 MaxSnapshotsPerInstance = 8;

	// World space events carry an absolute position so a change of LWC tile before they are read does not move them.
	// Local space positions pass through untransformed, as Cascade's ForceSpawn took the source's simulation space position.
	struct FWrittenEvent
	{
		FVector3d Position;
		FVector3f Velocity;
		bool bLocalSpace;
	};

	// An event in the receiving system's simulation space.
	struct FCascadeEvent
	{
		FVector3f Position;
		FVector3f Velocity;
	};

	struct FInbox
	{
		FCriticalSection Lock;
		TArray<FWrittenEvent> Events;
		int32 MaxEvents = 0;
		ECascadeEventType AcceptedType = ECascadeEventType::Any;
		bool bWarnedDropped = false;
	};

	// Shared by every Cascade Events interface of one system instance.
	struct FStore
	{
		FCriticalSection Lock;
		TMultiMap<FName, TSharedPtr<FInbox>> Receivers;
	};

	struct FInstanceData
	{
		FNiagaraSystemInstance* SystemInstance = nullptr;
		TSharedPtr<FStore> Store;
		TSharedPtr<FInbox> Inbox;
		FNiagaraEmitterID TargetEmitter;
		FRandomStream Random;

		// Cascade's tracking counts, for Frequency: events WriteEvent was asked for, and spawning passes for burst events.
		uint32 WrittenCount = 0;
		uint32 BurstCount = 0;

		// The owning emitter's spawned particle total at the last burst event check, so a frame that spawns nothing sends none.
		int32 LastTotalSpawned = 0;

		// For a kill receiver: the event arrived this frame, and, with bStopSpawningOnKill, it has arrived since the last reset.
		bool bKillThisFrame = false;
		bool bSpawningStopped = false;

		// The events spawned this frame and, per event, the end of its range of spawned particles.
		TArray<FWrittenEvent> ReceivedEvents;
		TArray<FCascadeEvent> Events;
		TArray<uint32> SpawnEnds;
		uint32 NextSnapshotId = 1;
	};

	// Snapshot zero means no events. After consuming, only the id is left in the tick's data, for SetShaderParameters to find.
	struct FGameToRenderData
	{
		uint32 SnapshotId = 0;
		TArray<FVector4f> EventData;
		TArray<uint32> SpawnEnds;
	};

	struct FSnapshot
	{
		uint32 SnapshotId = 0;
		TArray<FVector4f> EventData;
		TArray<uint32> SpawnEnds;
	};

	FCriticalSection StoresLock;
	TMap<FNiagaraSystemInstanceID, TWeakPtr<FStore>> Stores;

	TSharedPtr<FStore> AcquireStore(FNiagaraSystemInstanceID InstanceID)
	{
		FScopeLock ScopeLock(&StoresLock);
		TWeakPtr<FStore>& WeakStore = Stores.FindOrAdd(InstanceID);
		TSharedPtr<FStore> Store = WeakStore.Pin();
		if (!Store.IsValid())
		{
			Store = MakeShared<FStore>();
			WeakStore = Store;
		}
		return Store;
	}

	void ReleaseStore(FNiagaraSystemInstanceID InstanceID, TSharedPtr<FStore>& Store)
	{
		FScopeLock ScopeLock(&StoresLock);
		Store.Reset();
		const TWeakPtr<FStore>* WeakStore = Stores.Find(InstanceID);
		if (WeakStore != nullptr && !WeakStore->IsValid())
		{
			Stores.Remove(InstanceID);
		}
	}

	bool IsSentEvent(const TMap<FName, int32>& Frequencies, FName EventName, uint32 Count)
	{
		const int32* Frequency = Frequencies.Find(EventName);
		return Frequency == nullptr || *Frequency <= 1 || Count % uint32(*Frequency) == 0;
	}

	// Hands events to every receiver of the name that takes their type. The caller holds the store's lock.
	void SendEvents(const FInstanceData& InstanceData, FName EventName, ECascadeEventType EventType, TConstArrayView<FWrittenEvent> Events)
	{
		for (TMultiMap<FName, TSharedPtr<FInbox>>::TConstKeyIterator It = InstanceData.Store->Receivers.CreateConstKeyIterator(EventName); It; ++It)
		{
			FInbox& Inbox = *It.Value();
			if (Inbox.AcceptedType != ECascadeEventType::Any && EventType != ECascadeEventType::Any && Inbox.AcceptedType != EventType)
			{
				continue;
			}
			FScopeLock InboxLock(&Inbox.Lock);
			const int32 NumToAdd = FMath::Min(Events.Num(), Inbox.MaxEvents - Inbox.Events.Num());
			if (NumToAdd > 0)
			{
				Inbox.Events.Append(Events.GetData(), NumToAdd);
			}
			if (NumToAdd < Events.Num() && !Inbox.bWarnedDropped)
			{
				Inbox.bWarnedDropped = true;
				UE_LOGF(LogNiagaraCascadeEvents, Warning, "More than %d \"%ls\" events in one frame in %ls; later ones are dropped. Raise Max Events Per Frame on its receiver.", Inbox.MaxEvents, *EventName.ToString(), *InstanceData.SystemInstance->GetSystem()->GetName());
			}
		}
	}

	// The emitter whose scripts call this interface: the emitter a receiver spawns into, or whose spawning sends burst events.
	FNiagaraEmitterID FindOwningEmitter(UNiagaraDataInterface* DataInterface, FNiagaraSystemInstance* SystemInstance)
	{
		const UNiagaraEmitter* OwningEmitter = nullptr;
		FNiagaraDataInterfaceUtilities::ForEachVMFunction(DataInterface, SystemInstance, [&OwningEmitter](const UNiagaraScript* Script, const FVMExternalFunctionBindingInfo&)
		{
			OwningEmitter = Script != nullptr ? Script->GetTypedOuter<UNiagaraEmitter>() : nullptr;
			return OwningEmitter == nullptr;
		});
		if (OwningEmitter == nullptr)
		{
			FNiagaraDataInterfaceUtilities::ForEachGpuFunction(DataInterface, SystemInstance, [&OwningEmitter](const UNiagaraScript* Script, const FNiagaraDataInterfaceGeneratedFunction&)
			{
				OwningEmitter = Script != nullptr ? Script->GetTypedOuter<UNiagaraEmitter>() : nullptr;
				return OwningEmitter == nullptr;
			});
		}

		if (OwningEmitter != nullptr)
		{
			for (const FNiagaraEmitterInstanceRef& EmitterInstance : SystemInstance->GetEmitters())
			{
				if (EmitterInstance->GetEmitterHandle().GetInstance().Emitter == OwningEmitter)
				{
					return EmitterInstance->GetEmitterID();
				}
			}
		}
		return FNiagaraEmitterID();
	}

	struct FNDIProxy : public FNiagaraDataInterfaceProxy
	{
		virtual int32 PerInstanceDataPassedToRenderThreadSize() const override { return sizeof(FGameToRenderData); }

		virtual void ConsumePerInstanceDataFromGameThread(void* PerInstanceData, const FNiagaraSystemInstanceID& InstanceID) override
		{
			FGameToRenderData* DataFromGameThread = static_cast<FGameToRenderData*>(PerInstanceData);
			const uint32 SnapshotId = DataFromGameThread->SnapshotId;
			if (SnapshotId != 0)
			{
				TArray<FSnapshot>& Snapshots = Snapshots_RT.FindOrAdd(InstanceID);
				if (Snapshots.Num() >= MaxSnapshotsPerInstance)
				{
					Snapshots.RemoveAt(0);
				}
				FSnapshot& Snapshot = Snapshots.AddDefaulted_GetRef();
				Snapshot.SnapshotId = SnapshotId;
				Snapshot.EventData = MoveTemp(DataFromGameThread->EventData);
				Snapshot.SpawnEnds = MoveTemp(DataFromGameThread->SpawnEnds);
			}
			DataFromGameThread->~FGameToRenderData();
			new(DataFromGameThread) FGameToRenderData{ SnapshotId };
		}

		const FSnapshot* FindSnapshot(const FNiagaraDataInterfaceSetShaderParametersContext& Context) const
		{
			const FNiagaraComputeDataInterfaceInstanceData* TickData = Context.GetSystemTick().DIInstanceData;
			const int32* Offset = TickData != nullptr ? TickData->InterfaceProxiesToOffsets.Find(const_cast<FNDIProxy*>(this)) : nullptr;
			if (Offset == nullptr)
			{
				return nullptr;
			}

			const uint32 SnapshotId = reinterpret_cast<const FGameToRenderData*>(static_cast<const uint8*>(TickData->PerInstanceDataForRT) + *Offset)->SnapshotId;
			const TArray<FSnapshot>* Snapshots = Snapshots_RT.Find(Context.GetSystemInstanceID());
			if (SnapshotId == 0 || Snapshots == nullptr)
			{
				return nullptr;
			}
			return Snapshots->FindByPredicate([SnapshotId](const FSnapshot& Snapshot) { return Snapshot.SnapshotId == SnapshotId; });
		}

		TMap<FNiagaraSystemInstanceID, TArray<FSnapshot>> Snapshots_RT;
	};
}

UNiagaraDataInterfaceCascadeEvents::UNiagaraDataInterfaceCascadeEvents(FObjectInitializer const& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Proxy.Reset(new NiagaraDataInterfaceCascadeEventsPrivate::FNDIProxy());
}

void UNiagaraDataInterfaceCascadeEvents::PostInitProperties()
{
	Super::PostInitProperties();

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		ENiagaraTypeRegistryFlags Flags = ENiagaraTypeRegistryFlags::AllowAnyVariable | ENiagaraTypeRegistryFlags::AllowParameter;
		FNiagaraTypeRegistry::Register(FNiagaraTypeDefinition(GetClass()), Flags);
	}
}

bool UNiagaraDataInterfaceCascadeEvents::Equals(const UNiagaraDataInterface* Other) const
{
	if (!Super::Equals(Other))
	{
		return false;
	}

	const UNiagaraDataInterfaceCascadeEvents* OtherEvents = CastChecked<const UNiagaraDataInterfaceCascadeEvents>(Other);
	return OtherEvents->GeneratedEvents == GeneratedEvents
		&& OtherEvents->GeneratedEventType == GeneratedEventType
		&& OtherEvents->EventFrequencies.OrderIndependentCompareEqual(EventFrequencies)
		&& OtherEvents->GeneratedBurstEvents == GeneratedBurstEvents
		&& OtherEvents->BurstEventFrequencies.OrderIndependentCompareEqual(BurstEventFrequencies)
		&& OtherEvents->bReceiveEvents == bReceiveEvents
		&& OtherEvents->ReceivedEvent == ReceivedEvent
		&& OtherEvents->ReceivedEventType == ReceivedEventType
		&& OtherEvents->SpawnCountMin == SpawnCountMin
		&& OtherEvents->SpawnCountMax == SpawnCountMax
		&& OtherEvents->bKillOnEvent == bKillOnEvent
		&& OtherEvents->bStopSpawningOnKill == bStopSpawningOnKill
		&& OtherEvents->MaxEventsPerFrame == MaxEventsPerFrame;
}

bool UNiagaraDataInterfaceCascadeEvents::CopyToInternal(UNiagaraDataInterface* Destination) const
{
	if (!Super::CopyToInternal(Destination))
	{
		return false;
	}

	UNiagaraDataInterfaceCascadeEvents* DestinationEvents = CastChecked<UNiagaraDataInterfaceCascadeEvents>(Destination);
	DestinationEvents->GeneratedEvents = GeneratedEvents;
	DestinationEvents->GeneratedEventType = GeneratedEventType;
	DestinationEvents->EventFrequencies = EventFrequencies;
	DestinationEvents->GeneratedBurstEvents = GeneratedBurstEvents;
	DestinationEvents->BurstEventFrequencies = BurstEventFrequencies;
	DestinationEvents->bReceiveEvents = bReceiveEvents;
	DestinationEvents->ReceivedEvent = ReceivedEvent;
	DestinationEvents->ReceivedEventType = ReceivedEventType;
	DestinationEvents->SpawnCountMin = SpawnCountMin;
	DestinationEvents->SpawnCountMax = SpawnCountMax;
	DestinationEvents->bKillOnEvent = bKillOnEvent;
	DestinationEvents->bStopSpawningOnKill = bStopSpawningOnKill;
	DestinationEvents->MaxEventsPerFrame = MaxEventsPerFrame;
	return true;
}

bool UNiagaraDataInterfaceCascadeEvents::InitPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance)
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	FInstanceData* InstanceData = new(PerInstanceData) FInstanceData();
	InstanceData->SystemInstance = SystemInstance;
	InstanceData->Store = AcquireStore(SystemInstance->GetId());

	if (bReceiveEvents)
	{
		InstanceData->TargetEmitter = FindOwningEmitter(this, SystemInstance);

		const UNiagaraSystem* System = SystemInstance->GetSystem();
		const bool bDeterministic = System != nullptr && System->NeedsDeterminism();
		InstanceData->Random.Initialize(bDeterministic ? HashCombine(uint32(System->GetRandomSeed()), GetTypeHash(ReceivedEvent)) : FMath::Rand());

		InstanceData->Inbox = MakeShared<FInbox>();
		InstanceData->Inbox->MaxEvents = FMath::Max(MaxEventsPerFrame, 1);
		InstanceData->Inbox->AcceptedType = ReceivedEventType;
		FScopeLock ScopeLock(&InstanceData->Store->Lock);
		InstanceData->Store->Receivers.Add(ReceivedEvent, InstanceData->Inbox);
	}
	return true;
}

void UNiagaraDataInterfaceCascadeEvents::DestroyPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance)
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	FInstanceData* InstanceData = static_cast<FInstanceData*>(PerInstanceData);
	if (InstanceData->Inbox.IsValid())
	{
		FScopeLock ScopeLock(&InstanceData->Store->Lock);
		InstanceData->Store->Receivers.RemoveSingle(ReceivedEvent, InstanceData->Inbox);
	}
	ReleaseStore(SystemInstance->GetId(), InstanceData->Store);
	InstanceData->~FInstanceData();

	ENQUEUE_RENDER_COMMAND(RemoveProxy)
	(
		[RT_Proxy = GetProxyAs<FNDIProxy>(), InstanceID = SystemInstance->GetId()](FRHICommandListImmediate& CmdList)
		{
			RT_Proxy->Snapshots_RT.Remove(InstanceID);
		}
	);
}

int32 UNiagaraDataInterfaceCascadeEvents::PerInstanceDataSize() const
{
	return sizeof(NiagaraDataInterfaceCascadeEventsPrivate::FInstanceData);
}

bool UNiagaraDataInterfaceCascadeEvents::PerInstanceTick(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance, float DeltaSeconds)
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	FInstanceData* InstanceData = static_cast<FInstanceData*>(PerInstanceData);
	if (!InstanceData->Inbox.IsValid())
	{
		return false;
	}

	InstanceData->ReceivedEvents.Reset();
	{
		FScopeLock ScopeLock(&InstanceData->Inbox->Lock);
		Swap(InstanceData->ReceivedEvents, InstanceData->Inbox->Events);
	}

	// The first tick after a reset would otherwise spawn from the previous run's last events. This also drops the last warmup tick's events.
	if (SystemInstance->GetTickCount() == 0)
	{
		InstanceData->ReceivedEvents.Reset();
	}

	// Cascade's Kill Particles receiver kills the emitter's particles instead of spawning, and may stop it spawning until the system
	// resets. Warmup ends by restarting the tick count too, so a stop during warmup is forgotten. It leaves the emitter's event spawning
	// to its spawn receivers.
	if (bKillOnEvent)
	{
		if (SystemInstance->GetTickCount() == 0)
		{
			InstanceData->bSpawningStopped = false;
		}
		InstanceData->bKillThisFrame = InstanceData->ReceivedEvents.Num() > 0;
		InstanceData->bSpawningStopped |= InstanceData->bKillThisFrame && bStopSpawningOnKill;
		InstanceData->ReceivedEvents.Reset();
		return false;
	}

	const FVector3d TileOffset = FVector3d(SystemInstance->GetLWCTile()) * FLargeWorldRenderScalar::GetTileSize();
	InstanceData->Events.Reset(InstanceData->ReceivedEvents.Num());
	InstanceData->SpawnEnds.Reset(InstanceData->ReceivedEvents.Num());
	uint32 NumToSpawn = 0;
	for (const FWrittenEvent& Written : InstanceData->ReceivedEvents)
	{
		const FVector3d Position = Written.bLocalSpace ? Written.Position : Written.Position - TileOffset;
		InstanceData->Events.Add({ FVector3f(Position), Written.Velocity });

		const float Count = FMath::Lerp(SpawnCountMin, SpawnCountMax, InstanceData->Random.GetFraction());
		NumToSpawn += uint32(FMath::Max(FMath::RoundToInt(Count), 0));
		InstanceData->SpawnEnds.Add(NumToSpawn);
	}

	if (InstanceData->TargetEmitter.ID == INDEX_NONE)
	{
		InstanceData->TargetEmitter = FindOwningEmitter(this, SystemInstance);
	}

	FNiagaraEmitterInstance* EmitterInstance = SystemInstance->GetEmitterByID(InstanceData->TargetEmitter);
	FNiagaraEmitterInstanceImpl* StatefulEmitter = EmitterInstance != nullptr ? EmitterInstance->AsStateful() : nullptr;
	if (StatefulEmitter != nullptr)
	{
		// An emitter that does not tick keeps the spawn infos added for it, so replace rather than add.
		TArray<FNiagaraSpawnInfo>& SpawnInfos = StatefulEmitter->GetSpawnInfo();
		SpawnInfos.RemoveAll([](const FNiagaraSpawnInfo& Info) { return Info.SpawnGroup == EventSpawnGroup; });
		if (NumToSpawn > 0 && StatefulEmitter->IsActive())
		{
			SpawnInfos.Emplace(int32(NumToSpawn), 0.0f, 0.0f, EventSpawnGroup);
		}
	}
	return false;
}

bool UNiagaraDataInterfaceCascadeEvents::PerInstanceTickPostSimulate(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance, float DeltaSeconds)
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	FInstanceData* InstanceData = static_cast<FInstanceData*>(PerInstanceData);
	if (GeneratedBurstEvents.Num() == 0 || !InstanceData->Store.IsValid())
	{
		return false;
	}

	if (InstanceData->TargetEmitter.ID == INDEX_NONE)
	{
		InstanceData->TargetEmitter = FindOwningEmitter(this, SystemInstance);
	}

	// Cascade sends a burst event from each SpawnParticles call that spawns: one for the rate (with Spawn Per Unit), one for the burst list.
	FNiagaraEmitterInstance* EmitterInstance = SystemInstance->GetEmitterByID(InstanceData->TargetEmitter);
	FNiagaraEmitterInstanceImpl* StatefulEmitter = EmitterInstance != nullptr ? EmitterInstance->AsStateful() : nullptr;
	if (StatefulEmitter == nullptr)
	{
		return false;
	}

	// Spawn infos are requests. Cascade caps each SpawnParticles call at the room left, rate first, and a pass capped to zero sends nothing.
	// Sources are CPU emitters, as Cascade GPU emitters never send events, and a CPU emitter's total counts the particles it spawned.
	const int32 TotalSpawned = StatefulEmitter->GetTotalSpawnedParticles();
	const int32 NumSpawned = TotalSpawned - InstanceData->LastTotalSpawned;
	InstanceData->LastTotalSpawned = TotalSpawned;
	if (NumSpawned <= 0 || StatefulEmitter->GetExecutionState() != ENiagaraExecutionState::Active)
	{
		return false;
	}

	int32 RateCount = 0;
	int32 BurstSpawnCount = 0;
	for (const FNiagaraSpawnInfo& Info : StatefulEmitter->GetSpawnInfo())
	{
		if (Info.Count > 0 && Info.SpawnGroup != EventSpawnGroup)
		{
			int32& Count = Info.SpawnGroup == BurstSpawnGroup ? BurstSpawnCount : RateCount;
			Count += Info.Count;
		}
	}

	const bool bRateSpawned = RateCount > 0;
	const bool bBurstSpawned = BurstSpawnCount > 0 && NumSpawned > RateCount;
	const int32 NumPasses = int32(bRateSpawned) + int32(bBurstSpawned);
	const FWrittenEvent Event{ SystemInstance->GetWorldSpaceTransform().GetLocation(), FVector3f::ZeroVector, false };
	FScopeLock StoreLock(&InstanceData->Store->Lock);
	for (int32 Pass = 0; Pass < NumPasses; ++Pass)
	{
		++InstanceData->BurstCount;
		for (const FName& EventName : GeneratedBurstEvents)
		{
			if (IsSentEvent(BurstEventFrequencies, EventName, InstanceData->BurstCount))
			{
				SendEvents(*InstanceData, EventName, ECascadeEventType::Burst, MakeArrayView(&Event, 1));
			}
		}
	}
	return false;
}

void UNiagaraDataInterfaceCascadeEvents::ProvidePerInstanceDataForRenderThread(void* DataForRenderThread, void* PerInstanceData, const FNiagaraSystemInstanceID& SystemInstance)
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	FInstanceData* InstanceData = static_cast<FInstanceData*>(PerInstanceData);
	FGameToRenderData* RenderData = new(DataForRenderThread) FGameToRenderData();
	if (InstanceData->Events.Num() > 0)
	{
		RenderData->SnapshotId = InstanceData->NextSnapshotId++;
		if (InstanceData->NextSnapshotId == 0)
		{
			InstanceData->NextSnapshotId = 1;
		}
		RenderData->EventData.Reserve(InstanceData->Events.Num() * 2);
		for (const FCascadeEvent& Event : InstanceData->Events)
		{
			RenderData->EventData.Emplace(Event.Position, 0.0f);
			RenderData->EventData.Emplace(Event.Velocity, 0.0f);
		}
		RenderData->SpawnEnds = InstanceData->SpawnEnds;
	}
}

void UNiagaraDataInterfaceCascadeEvents::GetVMExternalFunction(const FVMExternalFunctionBindingInfo& BindingInfo, void* InstanceData, FVMExternalFunction& OutFunc)
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	if (BindingInfo.Name == WriteEventName)
	{
		OutFunc = FVMExternalFunction::CreateUObject(this, &UNiagaraDataInterfaceCascadeEvents::VMWriteEvent);
	}
	else if (BindingInfo.Name == GetEventSpawnName)
	{
		OutFunc = FVMExternalFunction::CreateUObject(this, &UNiagaraDataInterfaceCascadeEvents::VMGetEventSpawn);
	}
	else if (BindingInfo.Name == GetEventKillName)
	{
		OutFunc = FVMExternalFunction::CreateUObject(this, &UNiagaraDataInterfaceCascadeEvents::VMGetEventKill);
	}
}

void UNiagaraDataInterfaceCascadeEvents::VMWriteEvent(FVectorVMExternalFunctionContext& Context)
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	VectorVM::FUserPtrHandler<FInstanceData> InstanceData(Context);
	FNDIInputParam<bool> InWrite(Context);
	FNDIInputParam<bool> InLocalSpace(Context);
	FNDIInputParam<FVector3f> InPosition(Context);
	FNDIInputParam<FVector3f> InVelocity(Context);

	const FVector3d TileOffset = FVector3d(InstanceData->SystemInstance->GetLWCTile()) * FLargeWorldRenderScalar::GetTileSize();
	TArray<FWrittenEvent, TInlineAllocator<32>> NewEvents;
	for (int32 i = 0; i < Context.GetNumInstances(); ++i)
	{
		const bool bWrite = InWrite.GetAndAdvance();
		const bool bLocalSpace = InLocalSpace.GetAndAdvance();
		const FVector3d Position(InPosition.GetAndAdvance());
		const FVector3f Velocity = InVelocity.GetAndAdvance();
		if (bWrite)
		{
			NewEvents.Add({ bLocalSpace ? Position : Position + TileOffset, Velocity, bLocalSpace });
		}
	}

	if (NewEvents.Num() == 0 || !InstanceData->Store.IsValid())
	{
		return;
	}

	FScopeLock StoreLock(&InstanceData->Store->Lock);
	const uint32 FirstCount = InstanceData->WrittenCount + 1;
	InstanceData->WrittenCount += uint32(NewEvents.Num());
	TArray<FWrittenEvent, TInlineAllocator<32>> SentEvents;
	for (const FName& EventName : GeneratedEvents)
	{
		SentEvents.Reset();
		for (int32 Index = 0; Index < NewEvents.Num(); ++Index)
		{
			if (IsSentEvent(EventFrequencies, EventName, FirstCount + uint32(Index)))
			{
				SentEvents.Add(NewEvents[Index]);
			}
		}
		SendEvents(*InstanceData, EventName, GeneratedEventType, SentEvents);
	}
}

void UNiagaraDataInterfaceCascadeEvents::VMGetEventSpawn(FVectorVMExternalFunctionContext& Context)
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	VectorVM::FUserPtrHandler<FInstanceData> InstanceData(Context);
	FNDIInputParam<int32> InSpawnGroup(Context);
	FNDIOutputParam<bool> OutValid(Context);
	FNDIOutputParam<FVector3f> OutPosition(Context);
	FNDIOutputParam<FVector3f> OutVelocity(Context);

	for (int32 i = 0; i < Context.GetNumInstances(); ++i)
	{
		int32 EventIndex = INDEX_NONE;
		if (InSpawnGroup.GetAndAdvance() == EventSpawnGroup)
		{
			const uint32 SpawnIndex = uint32(Context.GetStartInstance() + i);
			EventIndex = Algo::UpperBound(InstanceData->SpawnEnds, SpawnIndex);
		}

		if (InstanceData->Events.IsValidIndex(EventIndex))
		{
			OutValid.SetAndAdvance(true);
			OutPosition.SetAndAdvance(InstanceData->Events[EventIndex].Position);
			OutVelocity.SetAndAdvance(InstanceData->Events[EventIndex].Velocity);
		}
		else
		{
			OutValid.SetAndAdvance(false);
			OutPosition.SetAndAdvance(FVector3f::ZeroVector);
			OutVelocity.SetAndAdvance(FVector3f::ZeroVector);
		}
	}
}

void UNiagaraDataInterfaceCascadeEvents::VMGetEventKill(FVectorVMExternalFunctionContext& Context)
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	VectorVM::FUserPtrHandler<FInstanceData> InstanceData(Context);
	FNDIOutputParam<bool> OutKill(Context);
	FNDIOutputParam<bool> OutSpawningStopped(Context);

	for (int32 i = 0; i < Context.GetNumInstances(); ++i)
	{
		OutKill.SetAndAdvance(InstanceData->bKillThisFrame);
		OutSpawningStopped.SetAndAdvance(InstanceData->bSpawningStopped);
	}
}

#if WITH_EDITORONLY_DATA
void UNiagaraDataInterfaceCascadeEvents::GetFunctionsInternal(TArray<FNiagaraFunctionSignature>& OutFunctions) const
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	FNiagaraFunctionSignature BaseSignature;
	BaseSignature.Inputs.Emplace(FNiagaraTypeDefinition(GetClass()), TEXT("CascadeEvents"));
	BaseSignature.bMemberFunction = true;
	BaseSignature.bRequiresContext = false;
	BaseSignature.ModuleUsageBitmask = ENiagaraScriptUsageMask::Particle;

	{
		FNiagaraFunctionSignature& Signature = OutFunctions.Add_GetRef(BaseSignature);
		Signature.Name = WriteEventName;
		Signature.Description = LOCTEXT("WriteEventDescription", "Sends an event, with this position and velocity, to every receiver of the generated events in this system instance. They spawn from it next frame.");
		Signature.bRequiresExecPin = true;
		Signature.bSupportsGPU = false;
		Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Write"));
		Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("LocalSpace"));
		Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Position"));
		Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Velocity"));
	}
	{
		FNiagaraFunctionSignature& Signature = OutFunctions.Add_GetRef(BaseSignature);
		Signature.Name = GetEventSpawnName;
		Signature.Description = LOCTEXT("GetEventSpawnDescription", "In particle spawn, the event a particle was spawned from. Valid is false for particles spawned any other way.");
		Signature.Inputs.Emplace(FNiagaraTypeDefinition::GetIntDef(), TEXT("SpawnGroup"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Valid"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Position"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Velocity"));
	}
	{
		FNiagaraFunctionSignature& Signature = OutFunctions.Add_GetRef(BaseSignature);
		Signature.Name = GetEventKillName;
		Signature.Description = LOCTEXT("GetEventKillDescription", "For a kill receiver: Kill is true the frame after ReceivedEvent arrives; SpawningStopped stays true from then until the system resets, with Stop Spawning On Kill.");
		Signature.bSupportsGPU = false;
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Kill"));
		Signature.Outputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("SpawningStopped"));
	}
}

bool UNiagaraDataInterfaceCascadeEvents::AppendCompileHash(FNiagaraCompileHashVisitor* InVisitor) const
{
	bool bSuccess = Super::AppendCompileHash(InVisitor);
	bSuccess &= InVisitor->UpdateShaderFile(NiagaraDataInterfaceCascadeEventsPrivate::TemplateShaderFile);
	bSuccess &= InVisitor->UpdateShaderParameters<FShaderParameters>();
	return bSuccess;
}

void UNiagaraDataInterfaceCascadeEvents::GetParameterDefinitionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo, FString& OutHLSL)
{
	const TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("ParameterName"), ParamInfo.DataInterfaceHLSLSymbol },
		{ TEXT("SpawnGroup"), EventSpawnGroup },
	};
	AppendTemplateHLSL(OutHLSL, NiagaraDataInterfaceCascadeEventsPrivate::TemplateShaderFile, TemplateArgs);
}

bool UNiagaraDataInterfaceCascadeEvents::GetFunctionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo, const FNiagaraDataInterfaceGeneratedFunction& FunctionInfo, int FunctionInstanceIndex, FString& OutHLSL)
{
	return FunctionInfo.DefinitionName == NiagaraDataInterfaceCascadeEventsPrivate::GetEventSpawnName;
}
#endif

void UNiagaraDataInterfaceCascadeEvents::BuildShaderParameters(FNiagaraShaderParametersBuilder& ShaderParametersBuilder) const
{
	ShaderParametersBuilder.AddNestedStruct<FShaderParameters>();
}

void UNiagaraDataInterfaceCascadeEvents::SetShaderParameters(const FNiagaraDataInterfaceSetShaderParametersContext& Context) const
{
	using namespace NiagaraDataInterfaceCascadeEventsPrivate;

	const FSnapshot* Snapshot = Context.GetProxy<FNDIProxy>().FindSnapshot(Context);
	FRDGBuilder& GraphBuilder = Context.GetGraphBuilder();

	FShaderParameters* ShaderParameters = Context.GetParameterNestedStruct<FShaderParameters>();
	if (Snapshot != nullptr && Snapshot->SpawnEnds.Num() > 0)
	{
		FRDGBufferRef EventBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(FVector4f), Snapshot->EventData.Num()), TEXT("NiagaraCascadeEvents"));
		FRDGBufferRef SpawnEndsBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), Snapshot->SpawnEnds.Num()), TEXT("NiagaraCascadeEventSpawnEnds"));
		GraphBuilder.QueueBufferUpload(EventBuffer, Snapshot->EventData.GetData(), Snapshot->EventData.Num() * Snapshot->EventData.GetTypeSize());
		GraphBuilder.QueueBufferUpload(SpawnEndsBuffer, Snapshot->SpawnEnds.GetData(), Snapshot->SpawnEnds.Num() * Snapshot->SpawnEnds.GetTypeSize());

		ShaderParameters->NumEvents = Snapshot->SpawnEnds.Num();
		ShaderParameters->EventData = GraphBuilder.CreateSRV(EventBuffer, PF_A32B32G32R32F);
		ShaderParameters->SpawnEnds = GraphBuilder.CreateSRV(SpawnEndsBuffer, PF_R32_UINT);
	}
	else
	{
		const FNiagaraGpuComputeDispatchInterface& DispatchInterface = Context.GetComputeDispatchInterface();
		ShaderParameters->NumEvents = 0;
		ShaderParameters->EventData = DispatchInterface.GetEmptyBufferSRV(GraphBuilder, PF_A32B32G32R32F);
		ShaderParameters->SpawnEnds = DispatchInterface.GetEmptyBufferSRV(GraphBuilder, PF_R32_UINT);
	}
}

#undef LOCTEXT_NAMESPACE
