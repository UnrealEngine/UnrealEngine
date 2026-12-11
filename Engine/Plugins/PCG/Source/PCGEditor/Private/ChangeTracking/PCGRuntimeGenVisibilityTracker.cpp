// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "Algo/NoneOf.h"
#include "Editor.h"
#include "EditorSupportDelegates.h"
#include "EngineShowFlags.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LevelEditorViewport.h"
#include "Misc/Optional.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace PCGRuntimeGenVisibilityTracker
{
	TOptional<TArray<int32>> GetHiddenTerrainShowFlags(const UWorld* InWorld)
	{
		TArray<FEngineShowFlags, TInlineAllocator<8>> ViewShowFlags;

		// The game viewport outlives a switch to simulating, where the level viewports render the play world in its place.
		if (const UGameViewportClient* GameViewport = InWorld->GetGameViewport(); GameViewport && GameViewport->Viewport && !GameViewport->IsSimulateInEditorViewport())
		{
			ViewShowFlags.Add(GameViewport->EngineShowFlags);
		}

		if (GEditor)
		{
			for (const FLevelEditorViewportClient* ViewportClient : GEditor->GetLevelViewportClients())
			{
				if (ViewportClient && ViewportClient->IsVisible() && ViewportClient->GetWorld() == InWorld)
				{
					ViewShowFlags.Add(ViewportClient->EngineShowFlags);
				}
			}
		}

		// A level viewport stops counting as visible when its tab is in the background, or after a long frame.
		if (ViewShowFlags.IsEmpty())
		{
			return NullOpt;
		}

		// Views render with the show flag console variables applied over their own flags.
		for (FEngineShowFlags& ShowFlags : ViewShowFlags)
		{
			ShowFlags.ApplyForcedFlags();
		}

		TArray<int32> HiddenShowFlags;

		for (const TPair<const UClass*, int32>& TerrainClass : FPCGModule::GetConstChangeTrackingRegistry().GetTerrainClasses())
		{
			const int32 ShowFlagIndex = TerrainClass.Value;
			if (ShowFlagIndex == INDEX_NONE || HiddenShowFlags.Contains(ShowFlagIndex))
			{
				continue;
			}

			if (Algo::NoneOf(ViewShowFlags, [ShowFlagIndex](const FEngineShowFlags& InShowFlags) { return InShowFlags.GetSingleFlag(ShowFlagIndex); }))
			{
				HiddenShowFlags.Add(ShowFlagIndex);
			}
		}

		return HiddenShowFlags;
	}

	/** Content generated from an original source is hidden while the actor owning it is hidden, or while all the terrain its graph tracks is hidden. */
	bool ShouldHideGeneratedContent(const IPCGGraphExecutionSource& InOriginalSource, UWorld* InWorld, TConstArrayView<int32> InHiddenTerrainShowFlags)
	{
		const bool bIsPlayWorld = InWorld->IsGameWorld();

		const AActor* Owner = InOriginalSource.GetExecutionState().GetTypedTarget<AActor>();
		if (!bIsPlayWorld && Owner && Owner->IsHiddenEd())
		{
			return true;
		}

		const FPCGChangeTrackingRegistry& Registry = FPCGModule::GetConstChangeTrackingRegistry();

		auto IsTerrainHidden = [&Registry, InHiddenTerrainShowFlags, bIsPlayWorld](const AActor& InTerrainActor)
		{
			return InHiddenTerrainShowFlags.Contains(Registry.GetTerrainShowFlagIndex(InTerrainActor.GetClass())) || (!bIsPlayWorld && InTerrainActor.IsHiddenEd());
		};

		bool bFoundHiddenTerrain = false;

		// Terrain is tracked by class or by path. Keys by tag are not supported, since a tag cannot be matched to a terrain class without resolving its actors.
		for (const FPCGSelectionKey& Key : InOriginalSource.GetExecutionState().GatherTrackingKeys())
		{
			if (Key.Selection == EPCGActorSelection::ByClass && Registry.IsTerrainClass(Key.SelectionClass.Get()))
			{
				for (TActorIterator<AActor> It(InWorld, Key.SelectionClass.Get()); It; ++It)
				{
					if (!IsTerrainHidden(**It))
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
					if (!IsTerrainHidden(*TerrainActor))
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
	RenderingAvailableRegistration.Bind(ERenderingAvailablePhase::PostScenes, [this]() { OnRenderingAvailable(); });
}

FPCGRuntimeGenVisibilityTracker::~FPCGRuntimeGenVisibilityTracker()
{
	FEditorSupportDelegates::ActorEditorVisibilityChanged.RemoveAll(this);
}

void FPCGRuntimeGenVisibilityTracker::OnRenderingAvailable()
{
	// Hiding skipped while the process could not render reported success, so nothing retries it. PostScenes runs after
	// loaded worlds have created their render scenes and re-registered component proxies, so Tick() can hide them directly.
	bUpdateAllSources = true;
	Tick();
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
	if (!InExecutionSource || !InExecutionSource->GetExecutionState().IsManagedByRuntimeGenSystem())
	{
		return;
	}

	// Only show flags hide content in a play world.
	const UWorld* World = Owner->GetWorld();
	if (World && World->IsGameWorld() && HiddenTerrainShowFlags.IsEmpty())
	{
		return;
	}

	// New content comes up visible, so a source that generated while it should be hidden must be hidden again.
	SourcesToUpdate.Add(Cast<UObject>(InExecutionSource));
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

	UWorld* World = Owner->GetWorld();
	if (!World)
	{
		return;
	}

	// Show flags have no change notification, so they are polled.
	if (TOptional<TArray<int32>> NewHiddenTerrainShowFlags = GetHiddenTerrainShowFlags(World); NewHiddenTerrainShowFlags && *NewHiddenTerrainShowFlags != HiddenTerrainShowFlags)
	{
		HiddenTerrainShowFlags = MoveTemp(*NewHiddenTerrainShowFlags);
		bUpdateAllSources = true;
	}

	if (!bUpdateAllSources && SourcesToUpdate.IsEmpty())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGRuntimeGenVisibilityTracker::Tick);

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
		const bool bShouldHide = FoundDecision ? *FoundDecision : OriginalToShouldHide.Add(OriginalSource, ShouldHideGeneratedContent(*OriginalSource, World, HiddenTerrainShowFlags));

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
