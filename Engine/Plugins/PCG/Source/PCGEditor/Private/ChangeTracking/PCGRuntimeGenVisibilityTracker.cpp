// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "ChangeTracking/PCGRuntimeGenVisibilityTracker.h"

#include "PCGComponentBase.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedResource.h"
#include "PCGManagedResourceContainer.h"
#include "PCGModule.h"
#include "PCGTrackingManager.h"
#include "Elements/PCGActorSelector.h"
#include "Subsystems/PCGSubsystem.h"

#include "Algo/AnyOf.h"
#include "EditorSupportDelegates.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace PCGRuntimeGenVisibilityTracker
{
	/** Content generated from an original source is hidden while the actor owning it is hidden, or while all the terrain its graph tracks is hidden. */
	bool ShouldHideGeneratedContent(const IPCGGraphExecutionSource& InOriginalSource, UWorld* InWorld)
	{
		const AActor* Owner = InOriginalSource.GetExecutionState().GetTypedTarget<AActor>();
		if (Owner && Owner->IsHiddenEd())
		{
			return true;
		}

		const FPCGChangeTrackingRegistry& Registry = FPCGModule::GetConstChangeTrackingRegistry();
		bool bFoundHiddenTerrain = false;

		// Terrain is tracked by class or by path. Keys by tag are not supported, since a tag cannot be matched to a terrain class without resolving its actors.
		for (const FPCGSelectionKey& Key : InOriginalSource.GetExecutionState().GatherTrackingKeys())
		{
			if (Key.Selection == EPCGActorSelection::ByClass && Registry.IsTerrainClass(Key.SelectionClass.Get()))
			{
				for (TActorIterator<AActor> It(InWorld, Key.SelectionClass.Get()); It; ++It)
				{
					if (!It->IsHiddenEd())
					{
						return false;
					}

					bFoundHiddenTerrain = true;
				}
			}
			else if (Key.Selection == EPCGActorSelection::ByPath)
			{
				const AActor* TerrainActor = Cast<AActor>(Key.GetObjectFromPath());
				if (TerrainActor && Registry.IsTerrainClass(TerrainActor->GetClass()))
				{
					if (!TerrainActor->IsHiddenEd())
					{
						return false;
					}

					bFoundHiddenTerrain = true;
				}
			}
		}

		return bFoundHiddenTerrain;
	}
}

const FLazyName FPCGRuntimeGenVisibilityTracker::Name = TEXT("RuntimeGenVisibilityTracker");

FPCGRuntimeGenVisibilityTracker::FPCGRuntimeGenVisibilityTracker(FPCGTrackingManager* InOwner)
	: IPCGChangeTracker(InOwner)
{
	FEditorSupportDelegates::ActorEditorVisibilityChanged.AddRaw(this, &FPCGRuntimeGenVisibilityTracker::OnActorEditorVisibilityChanged);
}

FPCGRuntimeGenVisibilityTracker::~FPCGRuntimeGenVisibilityTracker()
{
	FEditorSupportDelegates::ActorEditorVisibilityChanged.RemoveAll(this);
}

TUniquePtr<IPCGChangeTracker> FPCGRuntimeGenVisibilityTracker::MakeInstance(FPCGTrackingManager* InOwner)
{
	return TUniquePtr<IPCGChangeTracker>(new FPCGRuntimeGenVisibilityTracker(InOwner));
}

FName FPCGRuntimeGenVisibilityTracker::GetName()
{
	return Name.Resolve();
}

void FPCGRuntimeGenVisibilityTracker::OnExecutionSourceGeneratedOrCleaned(IPCGGraphExecutionSource* InExecutionSource)
{
	// New content comes up visible, so a source that generated while it should be hidden must be hidden again.
	if (InExecutionSource && InExecutionSource->GetExecutionState().IsManagedByRuntimeGenSystem())
	{
		SourcesToUpdate.Add(Cast<UObject>(InExecutionSource));
	}
}

void FPCGRuntimeGenVisibilityTracker::OnActorEditorVisibilityChanged(TConstArrayView<AActor*> InActors)
{
	// Nothing more to learn once a full update is already pending.
	if (bUpdateAllSources)
	{
		return;
	}

	const UWorld* World = Owner->GetWorld();
	bUpdateAllSources = Algo::AnyOf(InActors, [World](const AActor* InActor) { return InActor && InActor->GetWorld() == World; });
}

void FPCGRuntimeGenVisibilityTracker::Tick()
{
	using namespace PCGRuntimeGenVisibilityTracker;

	if (!bUpdateAllSources && SourcesToUpdate.IsEmpty())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGRuntimeGenVisibilityTracker::Tick);

	UWorld* World = Owner->GetWorld();
	if (!World || World->IsGameWorld())
	{
		return;
	}

	const UPCGSubsystem* Subsystem = UPCGSubsystem::GetInstance(World);
	if (!Subsystem)
	{
		return;
	}

	if (bUpdateAllSources)
	{
		bUpdateAllSources = false;

		// Queue every runtime generated source.
		for (IPCGGraphExecutionSource* OriginalSource : Subsystem->GetAllRegisteredExecutionSources())
		{
			if (!OriginalSource || !OriginalSource->GetExecutionState().IsManagedByRuntimeGenSystem())
			{
				continue;
			}

			SourcesToUpdate.Add(Cast<UObject>(OriginalSource));

			// Local sources that are not components have no target, so they hold no actors or components to hide.
			if (UPCGComponentBase* OriginalComponent = Cast<UPCGComponentBase>(OriginalSource); OriginalComponent && OriginalSource->GetExecutionState().IsPartitioned())
			{
				Subsystem->ForAllRegisteredLocalComponentBases(OriginalComponent, [this](UPCGComponentBase* InLocalComponent)
				{
					SourcesToUpdate.Add(InLocalComponent);
				});
			}
		}
	}

	// Every generated source of an original gets the same decision.
	TMap<const IPCGGraphExecutionSource*, bool> OriginalToShouldHide;

	// Sources that still have content to hide go back in the set for the next tick.
	const TSet<TWeakObjectPtr<UObject>> Sources = MoveTemp(SourcesToUpdate);
	SourcesToUpdate.Reset();

	for (const TWeakObjectPtr<UObject>& WeakSource : Sources)
	{
		IPCGGraphExecutionSource* GeneratedSource = Cast<IPCGGraphExecutionSource>(WeakSource.Get());
		const IPCGGraphExecutionSource* OriginalSource = GeneratedSource ? GeneratedSource->GetExecutionState().GetOriginalSource() : nullptr;

		if (!OriginalSource)
		{
			continue;
		}

		FPCGManagedResourceContainerHelper ContainerHelper(GeneratedSource);

		// Resources are inaccessible while a cleanup spans several ticks.
		if (!ContainerHelper.AreResourcesAccessible())
		{
			SourcesToUpdate.Add(WeakSource);
			continue;
		}

		if (ContainerHelper.IsEmpty())
		{
			continue;
		}

		const bool* FoundDecision = OriginalToShouldHide.Find(OriginalSource);
		const bool bShouldHide = FoundDecision ? *FoundDecision : OriginalToShouldHide.Add(OriginalSource, ShouldHideGeneratedContent(*OriginalSource, World));

		bool bApplied = true;
		ContainerHelper.ForEachManagedResource([bShouldHide, &bApplied](UPCGManagedResource* InResource)
		{
			bApplied &= InResource->SetHiddenInEditor(bShouldHide);
		});

		if (!bApplied)
		{
			SourcesToUpdate.Add(WeakSource);
		}
	}
}

#endif // WITH_EDITOR
