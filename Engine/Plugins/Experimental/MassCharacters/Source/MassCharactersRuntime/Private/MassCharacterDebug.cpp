// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassCharacterDebug.h"

#include "MassCharacterDebugTrait.h"
#include "MassCharacterFragments.h"
#include "MassCharacterSubsystem.h"
#include "MassCommonFragments.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassReplicationFragments.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationTypes.h"

#if WITH_MASSGAMEPLAY_DEBUG
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "MassCharacterSignificanceHandlers.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassLODSubsystem.h"
#include "UObject/UObjectIterator.h"

namespace UE::Mass::Characters::Debug
{
	int32 GDebugEnable = 0;
	FAutoConsoleVariableRef CVarDebugEnable(
		TEXT("mass.characters.debug.Enable"),
		GDebugEnable,
		TEXT("Enable MassCharacter debug visualization. 0 = Off, 1 = On"),
		ECVF_Cheat);

	int32 GDebugCategories = static_cast<int32>(EMassCharacterDebugCategory::Default);
	FAutoConsoleVariableRef CVarDebugCategories(
		TEXT("mass.characters.debug.Categories"),
		GDebugCategories,
		TEXT("Bitmask of debug categories to display. 1=Representation, 2=Interpolation, 4=Significance, 8=Animation, 16=Network"),
		ECVF_Cheat);

	float GDebugMaxDistance = 5000.0f;
	FAutoConsoleVariableRef CVarDebugMaxDistance(
		TEXT("mass.characters.debug.MaxDistance"),
		GDebugMaxDistance,
		TEXT("Maximum distance from camera to draw debug visualization"),
		ECVF_Cheat);

	FVector GDebugBoxSize(84.0f, 84.0f, 176.0f);

	void SetDebugBoxSize(const FVector& NewBoxSize)
	{
		GDebugBoxSize = NewBoxSize;
	}

	/** Single source of truth for the debug processor's fragment requirements.
	 *  Shared between ConfigureQueries (live processor) and DumpDebugState (one-shot console query)
	 *  so the two paths can never drift. */
	static void ConfigureCommonRequirements(FMassEntityQuery& Query)
	{
		Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
		Query.AddRequirement<FMassCharacterReplicatedTransformFragment>(EMassFragmentAccess::ReadOnly);
		Query.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadOnly);
		Query.AddRequirement<FMassNetworkIDFragment>(EMassFragmentAccess::ReadOnly);
		Query.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
		Query.AddRequirement<FMassCharacterInstancedAnimationFragment>(EMassFragmentAccess::ReadOnly);
		Query.AddConstSharedRequirement<FMassCharacterDebugVisualizationParameters>(EMassFragmentPresence::Optional);
		Query.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadOnly);
	}

	/** Builds debug text lines for a single entity across the given category mask. Shared by Execute() and DumpDebugState.
	 *  LocalViewers is the list of viewers belonging to local player controllers (same source used by the server). */
	void BuildEntityDebugText(
		FMassCharacterDebugData& OutDebugData,
		FMassEntityHandle EntityHandle,
		const FTransformFragment& TransformFragment,
		const FMassCharacterReplicatedTransformFragment& ReplicatedTransform,
		const FMassRepresentationFragment& RepresentationFragment,
		const FMassNetworkIDFragment& NetIDFragment,
		const FMassVelocityFragment& VelocityFragment,
		const FMassCharacterInstancedAnimationFragment& AnimFragment,
		const UMassCharacterSubsystem* CharacterSubsystem,
		UMassCharacterSignificanceHandler* SignificanceHandler,
		TConstArrayView<const FViewerInfo*> LocalViewers,
		EMassCharacterDebugCategory CategoryMask)
	{
		auto IsEnabled = [CategoryMask](EMassCharacterDebugCategory Category)
		{
			return EnumHasAnyFlags(CategoryMask, Category);
		};

		const FVector EntityLocation = TransformFragment.GetTransform().GetLocation();
		const EMassRepresentationType RepType = RepresentationFragment.CurrentRepresentation;
		const bool bIsMeshInstance = UE::Mass::Representation::IsValidMeshRepresentation(RepType);
		const bool bIsActor = (RepType == EMassRepresentationType::HighResSpawnedActor || RepType == EMassRepresentationType::LowResSpawnedActor);

		// Detect transition: pawn spawned but cosmetics/vis not ready yet (still showing ISM)
		const bool bHasSpawnedPawn = CharacterSubsystem->IsPawnLocallySpawnedForEntity(NetIDFragment.NetID);
		const bool bPawnVisEnabled = CharacterSubsystem->IsPawnVisualizationEnabledForEntity(NetIDFragment.NetID);
		const bool bIsTransitioning = bHasSpawnedPawn && !bPawnVisEnabled;

		// Set box color based on representation state. Magenta is a loud sentinel: if it appears,
		// EMassRepresentationType gained a new value and this switch needs updating.
		if (bIsTransitioning)
		{
			OutDebugData.BoxColor = FColor::Yellow;
		}
		else if (bIsActor)
		{
			OutDebugData.BoxColor = FColor::Green;
		}
		else if (bIsMeshInstance)
		{
			OutDebugData.BoxColor = FColor::Cyan;
		}
		else if (RepType == EMassRepresentationType::None)
		{
			OutDebugData.BoxColor = FColor::Red;
		}
		else
		{
			OutDebugData.BoxColor = FColor::Magenta;
		}

		// Representation category
		if (IsEnabled(EMassCharacterDebugCategory::Representation))
		{
			FString StateStr;
			if (bIsTransitioning)
			{
				StateStr = TEXT("[SWAP->PAWN]");
			}
			else if (bIsActor)
			{
				StateStr = TEXT("[PAWN]");
			}
			else if (bIsMeshInstance)
			{
				StateStr = TEXT("[MASS]");
			}
			else
			{
				StateStr = TEXT("[NO VIS]");
			}

			OutDebugData.DebugLines.Add(StateStr);
			OutDebugData.DebugLines.Add(FString::Printf(TEXT("Entity: %s  NetID: %u  Rep: %d"),
				*EntityHandle.DebugGetDescription(), NetIDFragment.NetID.GetValue(), static_cast<uint8>(RepType)));
		}

		// Interpolation category
		if (IsEnabled(EMassCharacterDebugCategory::Interpolation))
		{
			const float ChaseSpeed = ReplicatedTransform.LocalVelocity.Size2D();
			const float ExtrapolDelta = FVector::Dist(ReplicatedTransform.ExtrapolatedLocation, EntityLocation);

			OutDebugData.DebugLines.Add(FString::Printf(TEXT("Interp: chase=%.0f cm/s"), ChaseSpeed));
			OutDebugData.DebugLines.Add(FString::Printf(TEXT("Vel: (%.0f, %.0f, %.0f)  Spd: %.0f"),
				VelocityFragment.Value.X, VelocityFragment.Value.Y, VelocityFragment.Value.Z,
				VelocityFragment.Value.Size()));
			OutDebugData.DebugLines.Add(FString::Printf(TEXT("ExtrapolDelta: %.1f cm"), ExtrapolDelta));
		}

		// Significance category. Mirrors the server: pull the camera viewpoint per PC and use
		// default capsule dimensions (the server fragment isn't replicated).
		if (IsEnabled(EMassCharacterDebugCategory::Significance) && SignificanceHandler && LocalViewers.Num() > 0)
		{
			constexpr float DebugCapsuleHalfHeight = 88.f;
			constexpr float DebugCapsuleRadius = 34.f;
			FTransform AdjustedTransform = TransformFragment.GetTransform();
			AdjustedTransform.AddToTranslation(FVector(0, 0, DebugCapsuleHalfHeight));

			float LargestSignificance = 0.0f;
			FVector BestViewerLocation = FVector::ZeroVector;
			FVector BestViewerDirection = FVector::ForwardVector;

			for (const FViewerInfo* Viewer : LocalViewers)
			{
				if (!Viewer)
				{
					continue;
				}
				APlayerController* PC = Viewer->GetPlayerController();
				if (!PC)
				{
					continue;
				}
				FVector CameraLocation;
				FRotator CameraRotation;
				PC->GetPlayerViewPoint(CameraLocation, CameraRotation);
				const FVector CameraDirection = CameraRotation.Vector();

				const float ViewerSignificance = SignificanceHandler->GetReplicationSignificance(
					CameraLocation, CameraDirection, AdjustedTransform,
					DebugCapsuleRadius, DebugCapsuleHalfHeight);
				if (ViewerSignificance >= LargestSignificance)
				{
					LargestSignificance = ViewerSignificance;
					BestViewerLocation = CameraLocation;
					BestViewerDirection = CameraDirection;
				}
			}

			const FVector ViewerToEntity = AdjustedTransform.GetLocation() - BestViewerLocation;
			const float Distance = ViewerToEntity.Size();
			const float ViewAngleDeg = ViewerToEntity.IsNearlyZero() ? 0.0f :
				FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
					FVector::DotProduct(BestViewerDirection, ViewerToEntity.GetSafeNormal()), -1.0f, 1.0f)));

			OutDebugData.DebugLines.Add(FString::Printf(TEXT("Dist: %.0f  Angle: %.0f deg  Sig: %.3f"),
				Distance, ViewAngleDeg, LargestSignificance));
		}

		// Animation category
		if (IsEnabled(EMassCharacterDebugCategory::Animation))
		{
			OutDebugData.DebugLines.Add(FString::Printf(TEXT("AnimIdx: %d"), AnimFragment.AnimationIndex));
		}

		// Network category
		if (IsEnabled(EMassCharacterDebugCategory::Network))
		{
			const float RecvDelta = FVector::Dist(ReplicatedTransform.ReplicatedLocation, EntityLocation);
			OutDebugData.DebugLines.Add(FString::Printf(TEXT("NetID: %u  RecvDelta: %.1f cm"),
				NetIDFragment.NetID.GetValue(), RecvDelta));
		}
	}

	/** Locate the debug processor instance that runs in the given world. */
	static UMassCharacterDebugVisualizationProcessor* FindDebugProcessorForWorld(const UWorld* World)
	{
		if (!World)
		{
			return nullptr;
		}
		for (TObjectIterator<UMassCharacterDebugVisualizationProcessor> It; It; ++It)
		{
			if (IsValid(*It) && It->GetWorld() == World)
			{
				return *It;
			}
		}
		return nullptr;
	}
}

static void DumpDebugState(UWorld* World)
{
	using namespace UE::Mass::Characters::Debug;

	if (!World)
	{
		UE_LOGF(LogMassCharacters, Warning, "DumpDebugState: No world available");
		return;
	}

	UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (!EntitySubsystem)
	{
		UE_LOGF(LogMassCharacters, Warning, "DumpDebugState: No MassEntitySubsystem");
		return;
	}

	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();

	// Collect local viewers from the LOD subsystem (same source used by the server).
	// Filters to only local player controllers to match client-side perspective.
	TArray<const FViewerInfo*> LocalViewers;
	if (const UMassLODSubsystem* LODSubsystem = World->GetSubsystem<UMassLODSubsystem>())
	{
		const TArray<FViewerInfo>& AllViewers = LODSubsystem->GetViewers();
		for (const FViewerInfo& Viewer : AllViewers)
		{
			if (const APlayerController* PC = Viewer.GetPlayerController())
			{
				if (PC->IsLocalController())
				{
					LocalViewers.Add(&Viewer);
				}
			}
		}
	}

	// Find significance handler
	UMassCharacterSignificanceHandler* SignificanceHandler = nullptr;
	EntityManager.ForEachSharedFragment<FMassCharacterPawnReplicationFilterSharedFragment>(
		[&SignificanceHandler](FMassCharacterPawnReplicationFilterSharedFragment& SharedFragment)
	{
		if (SharedFragment.SignificanceCalculator.IsValid())
		{
			SignificanceHandler = SharedFragment.SignificanceCalculator.Get();
		}
	});

	FMassEntityQuery DumpQuery(EntityManager.AsShared());
	ConfigureCommonRequirements(DumpQuery);

	FMassExecutionContext ExecutionContext(EntityManager, /*DeltaTimeSeconds=*/0.0f, /*bFlushDeferredCommands=*/false);

	int32 EntityCount = 0;

	UE_LOGF(LogMassCharacters, Log, "========== MassCharacters Debug State Dump ==========");

	DumpQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& Context)
	{
		const UMassCharacterSubsystem* CharacterSubsystem = Context.GetSubsystem<UMassCharacterSubsystem>();
		if (!CharacterSubsystem)
		{
			return;
		}

		const TConstArrayView<FTransformFragment> TransformList = Context.GetFragmentView<FTransformFragment>();
		const TConstArrayView<FMassCharacterReplicatedTransformFragment> ReplicatedTransformList = Context.GetFragmentView<FMassCharacterReplicatedTransformFragment>();
		const TConstArrayView<FMassRepresentationFragment> RepresentationList = Context.GetFragmentView<FMassRepresentationFragment>();
		const TConstArrayView<FMassNetworkIDFragment> NetIDList = Context.GetFragmentView<FMassNetworkIDFragment>();
		const TConstArrayView<FMassVelocityFragment> VelocityList = Context.GetFragmentView<FMassVelocityFragment>();
		const TConstArrayView<FMassCharacterInstancedAnimationFragment> AnimList = Context.GetFragmentView<FMassCharacterInstancedAnimationFragment>();

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			FMassEntityHandle EntityHandle = Context.GetEntity(EntityIt);
			FMassCharacterDebugData DebugData;

			BuildEntityDebugText(DebugData, EntityHandle, TransformList[EntityIt], ReplicatedTransformList[EntityIt],
				RepresentationList[EntityIt], NetIDList[EntityIt], VelocityList[EntityIt], AnimList[EntityIt],
				CharacterSubsystem, SignificanceHandler, LocalViewers, EMassCharacterDebugCategory::All);

			const FVector Location = TransformList[EntityIt].GetTransform().GetLocation();
			UE_LOGF(LogMassCharacters, Log, "--- Entity %ls @ (%.0f, %.0f, %.0f) ---",
				*EntityHandle.DebugGetDescription(), Location.X, Location.Y, Location.Z);

			for (const FString& Line : DebugData.DebugLines)
			{
				UE_LOGF(LogMassCharacters, Log, "  %ls", *Line);
			}

			EntityCount++;
		}
	});

	UE_LOGF(LogMassCharacters, Log, "========== Total: %d entities ==========", EntityCount);
}

static FAutoConsoleCommand CmdDumpDebugState(
	TEXT("mass.characters.debug.DumpState"),
	TEXT("Dump current state of all MassCharacter entities to the log with all debug categories"),
	FConsoleCommandWithWorldDelegate::CreateStatic(&DumpDebugState));

void UMassCharacterDebugVisualizationProcessor::AddDebugText(const UWorld* World, FMassEntityHandle EntityHandle, UE::Mass::Characters::Debug::EMassCharacterDebugCategory Category, const FString& Text)
{
	using namespace UE::Mass::Characters::Debug;

	check(IsInGameThread());

	if (!IsDebugEnabled() || !IsCategoryEnabled(Category))
	{
		return;
	}

	if (UMassCharacterDebugVisualizationProcessor* Processor = FindDebugProcessorForWorld(World))
	{
		FMassCharacterDebugData& Data = Processor->DebugDataMap.FindOrAdd(EntityHandle);
		Data.DebugLines.Add(Text);
	}
}
#endif // WITH_MASSGAMEPLAY_DEBUG

UMassCharacterDebugVisualizationProcessor::UMassCharacterDebugVisualizationProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);

	bAutoRegisterWithProcessingPhases = true;
	// FrameEnd is the last phase, so any earlier processor's AddDebugText contributions are present
	// in DebugDataMap when this runs and gets included in the per-entity text.
	ProcessingPhase = EMassProcessingPhase::FrameEnd;

	bRequiresGameThreadExecution = true;
}

void UMassCharacterDebugVisualizationProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
#if WITH_MASSGAMEPLAY_DEBUG
	UE::Mass::Characters::Debug::ConfigureCommonRequirements(EntityQuery);
#endif
}

void UMassCharacterDebugVisualizationProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
#if WITH_MASSGAMEPLAY_DEBUG && UE_ENABLE_DEBUG_DRAWING
	using namespace UE::Mass::Characters::Debug;

	UWorld* World = Context.GetWorld();
	if (!World)
	{
		return;
	}

	if (!IsDebugEnabled())
	{
		return;
	}

	// Collect local viewers from the LOD subsystem (same source used by the server).
	// Filters to only local player controllers to match client-side perspective.
	TArray<const FViewerInfo*> LocalViewers;
	if (const UMassLODSubsystem* LODSubsystem = World->GetSubsystem<UMassLODSubsystem>())
	{
		const TArray<FViewerInfo>& AllViewers = LODSubsystem->GetViewers();
		for (const FViewerInfo& Viewer : AllViewers)
		{
			if (const APlayerController* PC = Viewer.GetPlayerController())
			{
				if (PC->IsLocalController())
				{
					LocalViewers.Add(&Viewer);
				}
			}
		}
	}

	const bool bHasViewer = LocalViewers.Num() > 0;
	const float MaxDistSq = FMath::Square(GDebugMaxDistance);
	const EMassCharacterDebugCategory CategoryMask = static_cast<EMassCharacterDebugCategory>(GDebugCategories);
	const bool bWantSignificance = EnumHasAnyFlags(CategoryMask, EMassCharacterDebugCategory::Significance);

	// Find the significance handler from the shared fragment (if one exists).
	// The trait adds this fragment to all net modes, so it's available on the client.
	UMassCharacterSignificanceHandler* SignificanceHandler = nullptr;
	if (bWantSignificance)
	{
		EntityManager.ForEachSharedFragment<FMassCharacterPawnReplicationFilterSharedFragment>(
			[&SignificanceHandler](FMassCharacterPawnReplicationFilterSharedFragment& SharedFragment)
		{
			if (SharedFragment.SignificanceCalculator.IsValid())
			{
				SignificanceHandler = SharedFragment.SignificanceCalculator.Get();
			}
		});
	}

	// Clear last frame's accumulated text. The actual debug draws self-expire via their
	// LifeTime/Duration (see comment near DrawDebugBox below).
	DebugDataMap.Reset();

	EntityQuery.ForEachEntityChunk(Context, [this, World, bHasViewer, &LocalViewers, SignificanceHandler, MaxDistSq, CategoryMask](FMassExecutionContext& Context)
	{
		const UMassCharacterSubsystem* CharacterSubsystem = Context.GetSubsystem<UMassCharacterSubsystem>();
		if (!CharacterSubsystem)
		{
			return;
		}

		const TConstArrayView<FTransformFragment> TransformList = Context.GetFragmentView<FTransformFragment>();
		const TConstArrayView<FMassCharacterReplicatedTransformFragment> ReplicatedTransformList = Context.GetFragmentView<FMassCharacterReplicatedTransformFragment>();
		const TConstArrayView<FMassRepresentationFragment> RepresentationList = Context.GetFragmentView<FMassRepresentationFragment>();
		const TConstArrayView<FMassNetworkIDFragment> NetIDList = Context.GetFragmentView<FMassNetworkIDFragment>();
		const TConstArrayView<FMassVelocityFragment> VelocityList = Context.GetFragmentView<FMassVelocityFragment>();
		const TConstArrayView<FMassCharacterInstancedAnimationFragment> AnimList = Context.GetFragmentView<FMassCharacterInstancedAnimationFragment>();

		// Per-archetype debug box override (from UMassCharacterDebugVisualizationTrait); falls back to the global default.
		const FMassCharacterDebugVisualizationParameters* DebugParams = Context.GetConstSharedFragmentPtr<FMassCharacterDebugVisualizationParameters>();
		const FVector BoxSize = DebugParams ? DebugParams->BoxSize : GDebugBoxSize;
		const FVector BoxHalfExtents = BoxSize * 0.5f;

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FVector EntityLocation = TransformList[EntityIt].GetTransform().GetLocation();

			// Distance cull: keep the entity if any local viewer (split-screen safe) is within range.
			if (bHasViewer)
			{
				bool bAnyViewerInRange = false;
				for (const FViewerInfo* Viewer : LocalViewers)
				{
					if (Viewer && FVector::DistSquared(Viewer->Location, EntityLocation) <= MaxDistSq)
					{
						bAnyViewerInRange = true;
						break;
					}
				}
				if (!bAnyViewerInRange)
				{
					continue;
				}
			}

			FMassEntityHandle EntityHandle = Context.GetEntity(EntityIt);
			FMassCharacterDebugData& DebugData = DebugDataMap.FindOrAdd(EntityHandle);

			BuildEntityDebugText(DebugData, EntityHandle, TransformList[EntityIt], ReplicatedTransformList[EntityIt],
				RepresentationList[EntityIt], NetIDList[EntityIt], VelocityList[EntityIt], AnimList[EntityIt],
				CharacterSubsystem, SignificanceHandler, LocalViewers, CategoryMask);

			// LifeTime > 0 routes to the WorldPersistent batcher (per DrawDebugHelpers), which is the only
			// way to survive PIE pause: the World/Foreground non-persistent batchers are flushed every
			// viewport draw by UGameViewportClient::Draw, even while the game tick is suspended.
			// Cost: at 60fps with 0.5s lifetime each box accumulates ~30 overlapping copies in steady state
			// (TickComponent expires them as RemainingLifeTime decrements). Acceptable for debug-only.
			// Text uses HUD render-delta which is game-time, so positive Duration also freezes on pause.
			constexpr float DebugDrawLifetime = 0.5f;
			constexpr float TextPaddingAboveBox = 24.0f;
			const FVector BoxLocation = EntityLocation + FVector(0.0f, 0.0f, BoxHalfExtents.Z);
			DrawDebugBox(World, BoxLocation, BoxHalfExtents, DebugData.BoxColor, /*bPersistentLines=*/false, DebugDrawLifetime);

			const FVector TextLocation = EntityLocation + FVector(0.0f, 0.0f, BoxSize.Z + TextPaddingAboveBox);
			FString CombinedText;
			for (const FString& Line : DebugData.DebugLines)
			{
				if (!CombinedText.IsEmpty())
				{
					CombinedText += TEXT("\n");
				}
				CombinedText += Line;
			}
			if (!CombinedText.IsEmpty())
			{
				DrawDebugString(World, TextLocation, CombinedText, nullptr, FColor::White, DebugDrawLifetime, /*bShadow=*/true, 0.75f);
			}
		}
	});
#endif // WITH_MASSGAMEPLAY_DEBUG && UE_ENABLE_DEBUG_DRAWING
}
