// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraphMassSubsystem.h"

#include "Engine/World.h"
#include "EntityCommonFragments.h"
#include "EntityMassHelper.h"
#include "ExecutionEngine.h"
#include "HAL/IConsoleManager.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/EntityManager.h"
#include "MassEndOfFrameSubsystem.h"
#include "MassEntitySubsystem.h"
#include "MassSubsystemBase.h"
#include "SceneGraphMassLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphMassSubsystem)

namespace UE::SceneGraph::Private
{
// Owned by the MassSimulation module, which EntityFramework.uplugin always enables through MassGameplay.
static constexpr const TCHAR* MassSimulationTickingEnabledCVarName = TEXT("mass.SimulationTickingEnabled");

static bool IsMassSimulationTickingEnabled()
{
	// The plugin dependency keeps the cvar registered, so a missing one is unexpected and is not reported as a disabled simulation.
	const IConsoleVariable* SimulationTickingEnabledCVar = IConsoleManager::Get().FindConsoleVariable(MassSimulationTickingEnabledCVarName);
	return SimulationTickingEnabledCVar == nullptr || SimulationTickingEnabledCVar->GetBool();
}
} // UE::SceneGraph::Private

bool USceneGraphMassSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// Created with the rest of the Mass core in a world that waits for a request.
	return UMassSubsystemBase::IsCoreCreationAllowed(Outer) && Super::ShouldCreateSubsystem(Outer);
}

bool USceneGraphMassSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// Follows the Mass core, which reaches the editor preview worlds in editor builds.
	// Without it nothing there orders the end-of-frame pass after the transform computation.
	return UMassSubsystemBase::DoesCoreSupportWorldType(WorldType);
}

void USceneGraphMassSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// UWorldExecutionSubsystem initializes first so its phase can host the node; a missing phase (ensure'd) leaves this world without publication.
	UWorldExecutionSubsystem* ExecutionSubsystem = Collection.InitializeDependency<UWorldExecutionSubsystem>();
	IExecutionPhase* PrePhysicsPhase = ExecutionSubsystem != nullptr ? ExecutionSubsystem->GetPrePhysics() : nullptr;
	if (ensureMsgf(PrePhysicsPhase != nullptr, TEXT("%hs: no PrePhysics execution phase - SceneGraph transforms will not publish into Mass in this world"), __FUNCTION__))
	{
		TransformQueue.PublicationNode = PrePhysicsPhase->RegisterFunction(
			[WeakWorld = TWeakObjectPtr<UWorld>(GetWorld())](float /*DeltaTime*/)
			{
				if (UWorld* World = WeakWorld.Get())
				{
					UE::SceneGraphAPI::Mass::FlushDirtyTransforms(World);
				}
			});
	}

	// The window's last node: after the transform computation the Setup stage publishes and the component proxy updates.
	UMassEndOfFrameSubsystem* EndOfFrameSubsystem = Collection.InitializeDependency<UMassEndOfFrameSubsystem>();
	if (EndOfFrameSubsystem != nullptr && ExecutionSubsystem != nullptr && ExecutionSubsystem->GetEndFrame() != nullptr)
	{
		EndOfFramePassNode = ExecutionSubsystem->GetEndFrame()->GetPostPhase().RegisterFunction(FName(TEXT("MassEndOfFramePass"))
			, [WeakSubsystem = TWeakObjectPtr<UMassEndOfFrameSubsystem>(EndOfFrameSubsystem)](float /*DeltaTime*/)
			{
				if (UMassEndOfFrameSubsystem* Subsystem = WeakSubsystem.Get())
				{
					// The node joins the graph at the execution manager's next Execute, so the subsystem's own listener covers the sends until this first run.
					Subsystem->ReleaseEndOfFramePoint();
					Subsystem->SendEndOfFrameUpdates();
				}
			});
	}

	// Archetype creation is the one event every SceneGraph entity build goes through, deferred or batched.
	// It fires per world only for compositions not seen before, so the check costs one bit test per new archetype and nothing per entity.
	if (UMassEntitySubsystem* EntitySubsystem = Collection.InitializeDependency<UMassEntitySubsystem>())
	{
		FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
		ObservedEntityManager = EntityManager.AsShared();
		OnNewArchetypeHandle = EntityManager.GetOnNewArchetypeEvent().AddUObject(this, &USceneGraphMassSubsystem::OnNewMassArchetype);
	}
}

void USceneGraphMassSubsystem::Deinitialize()
{
	TransformQueue.Release();
	ReleaseEndOfFramePassNode();

	if (const TSharedPtr<FMassEntityManager> EntityManager = ObservedEntityManager.Pin())
	{
		EntityManager->GetOnNewArchetypeEvent().Remove(OnNewArchetypeHandle);
	}
	ObservedEntityManager.Reset();
	OnNewArchetypeHandle.Reset();

	Super::Deinitialize();
}

void USceneGraphMassSubsystem::BeginDestroy()
{
	// A world purged without CleanupWorld skips Deinitialize, so the node comes off here.
	ReleaseEndOfFramePassNode();
	Super::BeginDestroy();
}

void USceneGraphMassSubsystem::ReleaseEndOfFramePassNode()
{
	// Tolerates an execution manager that is already gone at shutdown.
	if (FExecutionManager* ExecutionManager = FExecutionManager::TryGet())
	{
		ExecutionManager->Unregister(EndOfFramePassNode);
	}
}

void USceneGraphMassSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	ReportDisabledSimulationTickingOnce();
}

void USceneGraphMassSubsystem::OnNewMassArchetype(const FMassArchetypeHandle& ArchetypeHandle)
{
	if (bSceneGraphEntitiesInMass)
	{
		return;
	}

	const FMassArchetypeCompositionDescriptor Composition(ArchetypeHandle);
	if (!Composition.GetElementsBitSet().Contains<FVerseEntityFragment>())
	{
		return;
	}

	bSceneGraphEntitiesInMass = true;
	ReportDisabledSimulationTickingOnce();
}

void USceneGraphMassSubsystem::ReportDisabledSimulationTickingOnce()
{
	// UWorld::HasBegunPlay is still false while the subsystems are dispatched, so the subsystem's own begin-play flag is the one to test.
	if (bReportedDisabledSimulationTicking || !bSceneGraphEntitiesInMass || !HasCalledBeginPlay())
	{
		return;
	}

	// Editor worlds tick Mass regardless of the cvar (see UMassSimulationSubsystem::StartSimulation).
	const UWorld* World = GetWorld();
	if (World == nullptr || !World->IsGameWorld() || UE::SceneGraph::Private::IsMassSimulationTickingEnabled())
	{
		return;
	}

	bReportedDisabledSimulationTicking = true;
	UE_LOGF(LogSceneGraphMass, Warning
		, "%hs: SceneGraph entities built Mass entities in game world '%ls' while %ls is false, so Mass is not ticking this world"
		" and whatever presentation of theirs goes through Mass (per the SceneGraph.Mass.* cvars) stays empty."
		" Enable the cvar for this game mode, for example from its Game Feature Plugin's [PluginCVars_HighPriority] ini section,"
		" or keep SceneGraph out of Mass in it with SceneGraph.CreateMassEntity=0 and SceneGraph.Mass.Rendering.Enabled=0 without -UseSceneGraphMassRendering"
		" (Mass rendering forces the entities on)."
		, __FUNCTION__, *World->GetName(), UE::SceneGraph::Private::MassSimulationTickingEnabledCVarName);
}
