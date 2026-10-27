// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceSceneGraphSubsystem.h"

#include "CadenceEntityStateSource.h"
#include "CadencePredictsTickEventsComponent.h"
#include "Cadence/CadenceInputSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Engine/World.h"
#include "ExecutionEngine.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "PhysicsReplicationEntityComponent.h"
#include "UObject/UObjectHash.h"
#include "VerseInputReplicatedDataComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadenceSceneGraphSubsystem)

const APlayerState* UE::CadenceSceneGraph::ResolvePossessingPlayer(const verse::possessable_component* Possessable)
{
	return Possessable ? Possessable->ResolvePossessingPlayerState() : nullptr;
}

namespace UE::CadenceSceneGraph
{
	/** Verse-side features only Cadence uses; each is off by default and follows cadence.Enable. */
	static const TCHAR* const VerseIntegrationCVarNames[] =
	{
		TEXT("SceneGraph.Transform.StampReplicatedServerFrame"),
		TEXT("VerseInput.InputEventsOwnerRelevancy"),
	};

	static void SyncVerseIntegrationCVars()
	{
		IConsoleManager& ConsoleManager = IConsoleManager::Get();
		const IConsoleVariable* CadenceEnable = ConsoleManager.FindConsoleVariable(TEXT("cadence.Enable"));
		const bool bEnable = CadenceEnable != nullptr && CadenceEnable->GetInt() != 0;
		for (const TCHAR* Name : VerseIntegrationCVarNames)
		{
			if (IConsoleVariable* CVar = ConsoleManager.FindConsoleVariable(Name))
			{
				CVar->Set(bEnable, ECVF_SetByCode);
			}
		}
	}

	static int32 VerseIntegrationCVarSyncWorlds = 0;
	static FDelegateHandle VerseIntegrationCVarSyncHandle;

	/** Every world syncs at init, before its Verse simulation subscribes to input, since a Verse module may register its CVar after this plugin loads. */
	static void InstallVerseIntegrationCVarSync()
	{
		++VerseIntegrationCVarSyncWorlds;
		if (!VerseIntegrationCVarSyncHandle.IsValid())
		{
			if (IConsoleVariable* CadenceEnable = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Enable")))
			{
				VerseIntegrationCVarSyncHandle = CadenceEnable->OnChangedDelegate().AddLambda([](IConsoleVariable*) { SyncVerseIntegrationCVars(); });
			}
		}
		SyncVerseIntegrationCVars();
	}

	/** The last world to go removes the hook, so a later cadence.Enable change cannot call into an unloaded module. */
	static void UninstallVerseIntegrationCVarSync()
	{
		if (--VerseIntegrationCVarSyncWorlds > 0 || !VerseIntegrationCVarSyncHandle.IsValid())
		{
			return;
		}
		if (IConsoleVariable* CadenceEnable = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.Enable")))
		{
			CadenceEnable->OnChangedDelegate().Remove(VerseIntegrationCVarSyncHandle);
		}
		VerseIntegrationCVarSyncHandle.Reset();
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
		ServerInputAppliedHandle = Input->OnServerInputApplied.AddUObject(this, &UCadenceSceneGraphSubsystem::ApplyServerInputToVerse);
		InputSubsystem = Input;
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
		Input->OnServerInputApplied.Remove(ServerInputAppliedHandle);
	}
	ServerInputAppliedHandle.Reset();
	InputSubsystem.Reset();

	if (UCadenceSubsystem* Cadence = OrderedWith.Get(); Cadence != nullptr && OrderedPrePhysicsTick != nullptr)
	{
		Cadence->RemoveInputOrdering(*OrderedPrePhysicsTick);
	}
	OrderedPrePhysicsTick = nullptr;
	OrderedWith.Reset();

	UE::CadenceSceneGraph::UninstallVerseIntegrationCVarSync();

	Super::Deinitialize();
}

void UCadenceSceneGraphSubsystem::ApplyServerInputToVerse(APlayerController& SourcePC, const UInputAction* Action, ETriggerEvent TriggerEvent, const FCadenceInputEntry& Entry, uint64 ServerFrame)
{
	/** The component lives on the PlayerState, so it is looked up through the controller rather than on it. */
	TArray<UVerseReplicatedInputDataComponent*> VerseInputComponents;
	UVerseReplicatedInputDataComponent::GetComponentsForController(&SourcePC, VerseInputComponents);
	if (VerseInputComponents.IsEmpty())
	{
		return;
	}

	/** ConvertToType converts in place, so it runs on a copy. */
	FInputActionValue Converted = Entry.Value;
	const FVector Value = Converted.ConvertToType(EInputActionValueType::Axis3D).Get<FVector>();
	for (UVerseReplicatedInputDataComponent* VerseInput : VerseInputComponents)
	{
		VerseInput->Server_ApplyExternallyReplicatedInput(Action, Value, TriggerEvent, Entry.ElapsedProcessedTime);
	}
}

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
}

void UCadenceSceneGraphSubsystem::GatherTracked_GameThread(UWorld& World, TArray<FCadenceTrackedCandidate>& OutCandidates)
{
	/** One candidate per transform: an entity that is both possessed and ticking is tracked once. */
	TSet<verse::transform_component*> Tracked;
	auto AddCandidate = [&World, &OutCandidates, &Tracked](verse::entity* Entity, verse::possessable_component* Possessable)
	{
		verse::transform_component* Transform = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;

		/** A body Chaos simulates is rewound by the physics resim; restoring it on the game thread would fight the solver. */
		if (Transform == nullptr || Transform->GetWorld() != &World || Entity->GetComponentByType<verse::physics_replication_component>() != nullptr || Tracked.Contains(Transform))
		{
			return;
		}
		Tracked.Add(Transform);

		/** The transform component is the correlation object: it is what stamps and receives the replicated transform. */
		FCadenceTrackedCandidate& Candidate = OutCandidates.AddDefaulted_GetRef();
		Candidate.CorrelationObject = Transform;
		Candidate.MakeSource = [Transform, Possessable]() -> TSharedRef<ICadenceStateSource>
		{
			return MakeShared<FCadenceEntityTransformStateSource>(Transform, Possessable);
		};
	};

	/** Possessed entities: moved by their player's predicted input, which the source names so a resim re-fires it. */
	TArray<UObject*> Possessables;
	GetObjectsOfClass(verse::possessable_component::StaticClass(), Possessables);
	for (UObject* Object : Possessables)
	{
		verse::possessable_component* Possessable = Cast<verse::possessable_component>(Object);
		if (Possessable != nullptr && Possessable->GetWorld() == &World && UE::CadenceSceneGraph::ResolvePossessingPlayer(Possessable) != nullptr)
		{
			AddCandidate(Possessable->GetEntity(), Possessable);
		}
	}

	/** Entities a TickPredicts moves without a driver, such as a kinematic platform: untracked, the stock replication apply would stomp each predicted pose with the server's older one between two predicted ticks. */
	TArray<UObject*> TickEventsComponents;
	GetObjectsOfClass(verse::predicts_tick_events_component::StaticClass(), TickEventsComponents);
	for (UObject* Object : TickEventsComponents)
	{
		verse::predicts_tick_events_component* TickEvents = Cast<verse::predicts_tick_events_component>(Object);
		if (TickEvents != nullptr && TickEvents->GetWorld() == &World)
		{
			verse::entity* Entity = TickEvents->GetEntity();
			AddCandidate(Entity, Entity ? Entity->GetComponentByType<verse::possessable_component>() : nullptr);
		}
	}
}
