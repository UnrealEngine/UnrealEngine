// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceSceneGraphSubsystem.h"

#include "CadenceEntityStateSource.h"
#include "CadencePredictsTickSubsystem.h"
#include "Cadence/CadenceInputSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Engine/World.h"
#include "ExecutionEngine.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "PhysicsReplicationEntityComponent.h"
#include "UObject/UObjectHash.h"
#include "VerseInputReplicatedDataComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadenceSceneGraphSubsystem)

DEFINE_LOG_CATEGORY_STATIC(LogCadenceSceneGraph, Log, All);

namespace UE::CadenceSceneGraph::Private
{
	/**
	 * The entity Object is or belongs to: itself, or the nearest entity up its outer chain,
	 * which every component and inner object of an entity is outered to.
	 */
	verse::entity* EntityOwning(UObject* Object)
	{
		if (verse::entity* Entity = Cast<verse::entity>(Object))
		{
			return Entity;
		}
		return Object != nullptr ? Object->GetTypedOuter<verse::entity>() : nullptr;
	}

	/**
	 * Cadence frames a transform stays offered after predicted code last touched it, measured from the head:
	 * longer than the state ring, so a transform a deep rewind re-reads is still tracked
	 * when the replay reaches it, and short enough that a one-off read does not keep a ring forever.
	 */
	constexpr uint64 PredictedAccessKeepFrames = 300;
	static_assert(PredictedAccessKeepFrames > static_cast<uint64>(UE::Cadence::HistoryFrames), "a predicted access must outlive the state ring");

	static TAutoConsoleVariable<bool> CVarLogPredictedAccessTracking(
		TEXT("cadence.SceneGraph.LogPredictedAccessTracking"),
		false,
		TEXT("Log, once per tracked-object sync, how many transforms predicted accesses offer for tracking and how many aged out."));
}

const APlayerState* UE::CadenceSceneGraph::ResolvePossessingPlayer(const verse::possessable_component* Possessable)
{
	return Possessable ? Possessable->ResolvePossessingPlayerState() : nullptr;
}

void UE::CadenceSceneGraph::AddPredictedStateCandidate(UWorld& World, UObject* Owner, TSet<verse::transform_component*>& Offered, TArray<FCadenceTrackedCandidate>& OutCandidates)
{
	verse::entity* Entity = UE::CadenceSceneGraph::Private::EntityOwning(Owner);
	verse::transform_component* Transform = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
	if (Transform == nullptr || Transform->GetWorld() != &World || Entity->GetComponentByType<verse::physics_replication_component>() != nullptr || Offered.Contains(Transform))
	{
		return;
	}
	Offered.Add(Transform);

	/** The possessable names the player whose input a resim re-fires, null when no player drives the entity. */
	verse::possessable_component* Possessable = Entity->GetComponentByType<verse::possessable_component>();
	FCadenceTrackedCandidate& Candidate = OutCandidates.AddDefaulted_GetRef();
	Candidate.CorrelationObject = Transform;
	Candidate.MakeSource = [Transform, Possessable]() -> TSharedRef<ICadenceStateSource>
	{
		return MakeShared<FCadenceEntityTransformStateSource>(Transform, Possessable);
	};
}

UObject* UE::CadenceSceneGraph::ResolvePredictedStateOwner(UObject* Object)
{
	verse::entity* Entity = UE::CadenceSceneGraph::Private::EntityOwning(Object);
	verse::transform_component* Transform = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
	return Transform != nullptr ? Transform : Object;
}

namespace UE::CadenceSceneGraph
{
	/** Verse-side features only Cadence uses; each is off by default and follows cadence.Enable. VerseInput.InputEventsOwnerRelevancy stays off: player_input lives on the PlayerState, so every client resolves every player's input_events, which observers need to predict other players' Verse input. */
	static const TCHAR* const VerseIntegrationCVarNames[] =
	{
		TEXT("SceneGraph.Transform.StampReplicatedServerFrame"),
	};

	/** Verse-side features that Cadence replaces while it runs with cadence.Input.ScheduleForwardedInput 0. The frame-stamped Cadence fan-out carries a player's input to the other clients instead of the VerseInput forward. Released, not inverted, when Cadence stops. */
	static const TCHAR* const VerseIntegrationCVarNamesOffWhileRunning[] =
	{
		TEXT("verse.input.simproxy.Forward"),
	};

	/** The CVars that decide the sync. A change to either one syncs again. */
	static const TCHAR* const VerseIntegrationSyncTriggers[] =
	{
		TEXT("cadence.Enable"),
		TEXT("cadence.Input.ScheduleForwardedInput"),
	};

	static void SyncVerseIntegrationCVars()
	{
		IConsoleManager& ConsoleManager = IConsoleManager::Get();
		const IConsoleVariable* CadenceEnable = ConsoleManager.FindConsoleVariable(TEXT("cadence.Enable"));
		const bool bEnable = CadenceEnable != nullptr && CadenceEnable->GetInt() != 0;
		const bool bReplaceWhileRunning = bEnable && !UCadenceInputSubsystem::SchedulesForwardedInput();
		for (const TCHAR* Name : VerseIntegrationCVarNames)
		{
			if (IConsoleVariable* CVar = ConsoleManager.FindConsoleVariable(Name))
			{
				CVar->Set(bEnable, ECVF_SetByCode);
			}
		}
		for (const TCHAR* Name : VerseIntegrationCVarNamesOffWhileRunning)
		{
			if (IConsoleVariable* CVar = ConsoleManager.FindConsoleVariable(Name))
			{
				if (bReplaceWhileRunning)
				{
					CVar->Set(false, ECVF_SetByCode);
				}
				else
				{
					CVar->Unset(ECVF_SetByCode);
				}
			}
		}
	}

	static int32 VerseIntegrationCVarSyncWorlds = 0;
	static FDelegateHandle VerseIntegrationCVarSyncHandles[UE_ARRAY_COUNT(VerseIntegrationSyncTriggers)];

	/** Every world syncs at init, before its Verse simulation subscribes to input, since a Verse module may register its CVar after this plugin loads. */
	static void InstallVerseIntegrationCVarSync()
	{
		++VerseIntegrationCVarSyncWorlds;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(VerseIntegrationSyncTriggers); ++Index)
		{
			IConsoleVariable* Trigger = IConsoleManager::Get().FindConsoleVariable(VerseIntegrationSyncTriggers[Index]);
			if (Trigger && !VerseIntegrationCVarSyncHandles[Index].IsValid())
			{
				VerseIntegrationCVarSyncHandles[Index] = Trigger->OnChangedDelegate().AddLambda([](IConsoleVariable*) { SyncVerseIntegrationCVars(); });
			}
		}
		SyncVerseIntegrationCVars();
	}

	/** The last world to go removes the hooks, so a later change cannot call into an unloaded module. */
	static void UninstallVerseIntegrationCVarSync()
	{
		if (--VerseIntegrationCVarSyncWorlds > 0)
		{
			return;
		}
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(VerseIntegrationSyncTriggers); ++Index)
		{
			IConsoleVariable* Trigger = IConsoleManager::Get().FindConsoleVariable(VerseIntegrationSyncTriggers[Index]);
			if (Trigger && VerseIntegrationCVarSyncHandles[Index].IsValid())
			{
				Trigger->OnChangedDelegate().Remove(VerseIntegrationCVarSyncHandles[Index]);
			}
			VerseIntegrationCVarSyncHandles[Index].Reset();
		}
	}
}

bool UCadenceSceneGraphSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCadenceSceneGraphSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	UE::CadenceSceneGraph::InstallVerseIntegrationCVarSync();

	if (UCadenceStateCacheSubsystem* StateCache = Collection.InitializeDependency<UCadenceStateCacheSubsystem>())
	{
		StateCache->AddTrackingProvider(this);
		RegisteredWith = StateCache;
	}

	if (UCadenceInputSubsystem* Input = Collection.InitializeDependency<UCadenceInputSubsystem>())
	{
		RemoteInputFiredHandle = Input->OnClientRemoteInputFired.AddUObject(this, &UCadenceSceneGraphSubsystem::SignalRemoteVerseInput);
		ReplayLocalInputHandle = Input->OnReplayLocalInput.AddUObject(this, &UCadenceSceneGraphSubsystem::ReplayClientVerseInput);
		InputSubsystem = Input;
	}

	/** Process-wide VerseInput hooks; each handler keeps to this world's components. */
	ServerInputRaisedHandle = UVerseReplicatedInputDataComponent::OnServerInputRaised().AddUObject(this, &UCadenceSceneGraphSubsystem::RecordServerVerseInput);
	ClientInputExecutedHandle = UVerseReplicatedInputDataComponent::OnClientInputExecuted().AddUObject(this, &UCadenceSceneGraphSubsystem::RecordClientVerseInput);

	/** The tick subsystem knows objects only. */
	/** This subsystem tells it which object the state cache tracks a handler's object by. */
	if (UCadencePredictsTickSubsystem* PredictsTick = Collection.InitializeDependency<UCadencePredictsTickSubsystem>())
	{
		PredictsTick->SetPredictedStateOwnerResolver(FCadencePredictedStateOwner::CreateStatic(&UE::CadenceSceneGraph::ResolvePredictedStateOwner));
	}
}

void UCadenceSceneGraphSubsystem::Deinitialize()
{
	if (UCadenceStateCacheSubsystem* StateCache = RegisteredWith.Get())
	{
		StateCache->RemoveTrackingProvider(this);
	}
	RegisteredWith.Reset();

	if (UCadenceInputSubsystem* Input = InputSubsystem.Get())
	{
		Input->OnClientRemoteInputFired.Remove(RemoteInputFiredHandle);
		Input->OnReplayLocalInput.Remove(ReplayLocalInputHandle);
	}
	RemoteInputFiredHandle.Reset();
	ReplayLocalInputHandle.Reset();
	InputSubsystem.Reset();

	UVerseReplicatedInputDataComponent::OnServerInputRaised().Remove(ServerInputRaisedHandle);
	UVerseReplicatedInputDataComponent::OnClientInputExecuted().Remove(ClientInputExecutedHandle);
	ServerInputRaisedHandle.Reset();
	ClientInputExecutedHandle.Reset();
	ClientVerseInputRecords.Empty();

	if (UCadenceSubsystem* Cadence = OrderedWith.Get(); Cadence != nullptr && OrderedPrePhysicsTick != nullptr)
	{
		Cadence->RemoveInputOrdering(*OrderedPrePhysicsTick);
	}
	OrderedPrePhysicsTick = nullptr;
	OrderedWith.Reset();

	UE::CadenceSceneGraph::UninstallVerseIntegrationCVarSync();

	Super::Deinitialize();
}

void UCadenceSceneGraphSubsystem::RecordServerVerseInput(UVerseReplicatedInputDataComponent& Component, const UInputAction* Action, const FVector& Value, ETriggerEvent TriggerEvent, float ElapsedTime)
{
	UCadenceInputSubsystem* Input = InputSubsystem.Get();
	const APlayerController* SourcePC = Component.GetOwningPlayerController();
	/** With cadence.Input.ScheduleForwardedInput the component's own forward carries the input to the other clients, so Cadence's fan-out must not carry it too. */
	if (Input == nullptr || SourcePC == nullptr || Component.GetWorld() != GetWorld() || UCadenceInputSubsystem::SchedulesForwardedInput())
	{
		return;
	}
	Input->ServerRecordExternallyAppliedInput(*SourcePC, Action, TriggerEvent, Value, ElapsedTime);
}

void UCadenceSceneGraphSubsystem::SignalRemoteVerseInput(const APlayerState& SourcePS, const UInputAction* Action, ETriggerEvent TriggerEvent, const FCadenceInputEntry& Entry, uint64 LocalFrame, bool bResim)
{
	/** A client has no controller for another player; its player_input copy lives on the PlayerState. */
	TArray<UVerseReplicatedInputDataComponent*> Components;
	SourcePS.GetComponents(Components);
	if (Components.IsEmpty())
	{
		return;
	}

	/** ConvertToType converts in place, so it runs on a copy. */
	FInputActionValue Converted = Entry.Value;
	const FVector Value = Converted.ConvertToType(EInputActionValueType::Axis3D).Get<FVector>();
	for (UVerseReplicatedInputDataComponent* Component : Components)
	{
		Component->Client_SignalExternallyDeliveredInput(Action, Value, TriggerEvent, Entry.ElapsedProcessedTime);
	}
}

void UCadenceSceneGraphSubsystem::RecordClientVerseInput(UVerseReplicatedInputDataComponent& Component, const UInputAction* Action, const FVector& Value, ETriggerEvent TriggerEvent, float ElapsedTime)
{
	UWorld* World = GetWorld();
	const APlayerController* PC = Component.GetOwningPlayerController();
	if (World == nullptr || Component.GetWorld() != World || World->GetNetMode() != NM_Client || PC == nullptr || !PC->IsLocalController())
	{
		return;
	}

	/** Cadence's own recorder replays this player; one record per frame or the input fires twice. */
	if (UCadenceInputSubsystem::HasLocalRecorder(PC) || !UCadenceInputSubsystem::IsInputEnabled() || UCadenceSubsystem::GetActiveFor(World) == nullptr)
	{
		return;
	}

	const uint64 Frame = UCadenceSubsystem::GetLocalInputFrameKey(World);
	TArray<FRecordedVerseInputFrame>& Ring = ClientVerseInputRecords.FindOrAdd(PC);
	if (Ring.Num() != UE::Cadence::HistoryFrames)
	{
		Ring.SetNum(UE::Cadence::HistoryFrames);
	}
	FRecordedVerseInputFrame& Slot = Ring[Frame % UE::Cadence::HistoryFrames];
	if (Slot.Frame != Frame)
	{
		Slot.Frame = Frame;
		Slot.Inputs.Reset();
	}
	Slot.Inputs.Add(FRecordedVerseInput{ Action, Value, TriggerEvent, ElapsedTime });
}

void UCadenceSceneGraphSubsystem::ReplayClientVerseInput(const APlayerController& PC, uint64 LocalFrame, ECadenceReplayInput Mode)
{
	const TArray<FRecordedVerseInputFrame>* Ring = ClientVerseInputRecords.Find(&PC);
	if (Ring == nullptr || Ring->IsEmpty())
	{
		return;
	}
	const FRecordedVerseInputFrame& Slot = (*Ring)[LocalFrame % Ring->Num()];
	if (Slot.Frame != LocalFrame)
	{
		return;
	}

	TArray<UVerseReplicatedInputDataComponent*> Components;
	UVerseReplicatedInputDataComponent::GetComponentsForController(&PC, Components);
	if (Components.IsEmpty())
	{
		return;
	}

	/** Copied: a signalled handler runs Verse that can touch the records. */
	const TArray<FRecordedVerseInput, TInlineAllocator<4>> Inputs = Slot.Inputs;
	for (const FRecordedVerseInput& Input : Inputs)
	{
		const UInputAction* Action = Input.Action.Get();
		if (Action == nullptr)
		{
			continue;
		}
		for (UVerseReplicatedInputDataComponent* Component : Components)
		{
			Component->Client_SignalExternallyDeliveredInput(Action, Input.Value, Input.TriggerEvent, Input.ElapsedTime);
		}
	}
}

#if WITH_CHAOS_VISUAL_DEBUGGER
void UCadenceSceneGraphSubsystem::ForEachRecordedVerseInputForVD(const APlayerController& PC, uint64 LocalFrame, TFunctionRef<void(const UInputAction* Action, const FVector& Value, ETriggerEvent TriggerEvent, float ElapsedTime)> Visit) const
{
	/** The slot and action checks are ReplayClientVerseInput's, so the records show what a replay of the frame re-raises. */
	const TArray<FRecordedVerseInputFrame>* Ring = ClientVerseInputRecords.Find(&PC);
	if (Ring == nullptr || Ring->IsEmpty())
	{
		return;
	}
	const FRecordedVerseInputFrame& Slot = (*Ring)[LocalFrame % Ring->Num()];
	if (Slot.Frame != LocalFrame)
	{
		return;
	}
	for (const FRecordedVerseInput& Input : Slot.Inputs)
	{
		if (const UInputAction* Action = Input.Action.Get())
		{
			Visit(Action, Input.Value, Input.TriggerEvent, Input.ElapsedTime);
		}
	}
}
#endif

void UCadenceSceneGraphSubsystem::EnsurePrePhysicsOrderedAfterInput()
{
	UWorld* World = GetWorld();
	UCadenceSubsystem* Cadence = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr;
	UWorldExecutionSubsystem* Execution = World ? World->GetSubsystem<UWorldExecutionSubsystem>() : nullptr;
	FTickFunction* PrePhysicsTick = Execution ? Execution->GetPrePhysicsTickFunction() : nullptr;
	if (PrePhysicsTick == OrderedPrePhysicsTick && Cadence == OrderedWith.Get())
	{
		return;
	}

	if (UCadenceSubsystem* PreviousCadence = OrderedWith.Get(); PreviousCadence != nullptr && OrderedPrePhysicsTick != nullptr)
	{
		PreviousCadence->RemoveInputOrdering(*OrderedPrePhysicsTick);
	}

	/** Cadence keeps the prerequisites current, and holds them only while it runs. */
	if (Cadence != nullptr && PrePhysicsTick != nullptr)
	{
		Cadence->OrderAfterLocalInput(*PrePhysicsTick);
	}
	OrderedPrePhysicsTick = PrePhysicsTick;
	OrderedWith = Cadence;
}

TStatId UCadenceSceneGraphSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCadenceSceneGraphSubsystem, STATGROUP_Tickables);
}

void UCadenceSceneGraphSubsystem::Tick(float DeltaTime)
{
	EnsurePrePhysicsOrderedAfterInput();

	for (auto It = ClientVerseInputRecords.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

void UCadenceSceneGraphSubsystem::GatherTracked_GameThread(UWorld& World, TArray<FCadenceTrackedCandidate>& OutCandidates)
{
	/** Possessed entities: moved by their player's predicted input, which the source names so a resim re-fires it. */
	TSet<verse::transform_component*> Offered;
	TArray<UObject*> Possessables;
	GetObjectsOfClass(verse::possessable_component::StaticClass(), Possessables);
	for (UObject* Object : Possessables)
	{
		verse::possessable_component* Possessable = Cast<verse::possessable_component>(Object);
		if (Possessable != nullptr && Possessable->GetWorld() == &World && UE::CadenceSceneGraph::ResolvePossessingPlayer(Possessable) != nullptr)
		{
			UE::CadenceSceneGraph::AddPredictedStateCandidate(World, Possessable, Offered, OutCandidates);
		}
	}

	/** Objects whose <predicts> handlers a replay re-runs: the entity state they predict is rewound with them. */
	if (const UCadencePredictsTickSubsystem* PredictsTick = World.GetSubsystem<UCadencePredictsTickSubsystem>())
	{
		TArray<UObject*> Objects;
		PredictsTick->GetReplayedHandlerObjects(Objects);
		for (UObject* Object : Objects)
		{
			UE::CadenceSceneGraph::AddPredictedStateCandidate(World, Object, Offered, OutCandidates);
		}
	}

	/**
	 * Transforms predicted Verse code read or wrote lately, with the transforms their globals follow:
	 * tracked so a rewind restores them and a replayed frame plays a server-driven one back.
	 * Dropped once the accesses stop.
	 * The sync runs outside replays, so the frame here is the head.
	 */
	const uint64 HeadFrame = UCadenceSubsystem::GetCadenceFrameNumber(&World);
	int32 AgedOut = 0;
	for (TMap<TObjectKey<verse::transform_component>, FPredictedAccess>::TIterator It = PredictedAccesses.CreateIterator(); It; ++It)
	{
		verse::transform_component* Transform = It.Value().Transform.Get();
		if (Transform == nullptr || HeadFrame > It.Value().LastAccessFrame + UE::CadenceSceneGraph::Private::PredictedAccessKeepFrames)
		{
			It.RemoveCurrent();
			++AgedOut;
			continue;
		}
		UE::CadenceSceneGraph::AddPredictedStateCandidate(World, Transform, Offered, OutCandidates);
	}
	if (UE::CadenceSceneGraph::Private::CVarLogPredictedAccessTracking.GetValueOnGameThread())
	{
		UE_LOGF(LogCadenceSceneGraph, Log, "[%ls] predicted accesses offer %d transform(s) for tracking at frame %llu, %d aged out", *GetNameSafe(&World), PredictedAccesses.Num(), (unsigned long long)HeadFrame, AgedOut);
	}
}

void UCadenceSceneGraphSubsystem::TrackPredictedState_GameThread(UObject& Object)
{
	verse::transform_component* Transform = Cast<verse::transform_component>(&Object);
	if (Transform == nullptr || Transform->GetWorld() != GetWorld())
	{
		return;
	}

	/**
	 * The transform and every transform its global follows up the chain,
	 * parent or origin: a rewind restores those first,
	 * and a replayed frame plays a server-driven one back, so the dependent global heals right.
	 * A replayed access names an older frame than the head, so a stamp only ever moves forward.
	 * A transform noted at this frame or later noted its chain with it, so the walk ends there.
	 * That also ends an origin loop, which nothing refuses at runtime.
	 */
	const uint64 Frame = UCadenceSubsystem::GetCadenceFrameNumber(GetWorld());
	for (const verse::entity* Entity = Transform->GetEntity(); Entity != nullptr; Entity = verse::transform_component::GetOriginParentEntity(Entity))
	{
		if (verse::transform_component* Ancestor = Entity->GetComponentByType<verse::transform_component>())
		{
			FPredictedAccess& Access = PredictedAccesses.FindOrAdd(TObjectKey<verse::transform_component>(Ancestor));
			if (Access.Transform.Get() == Ancestor && Access.LastAccessFrame >= Frame)
			{
				return;
			}
			Access.Transform = Ancestor;
			Access.LastAccessFrame = Frame;
		}
	}
}
