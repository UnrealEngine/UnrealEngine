// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharacterActorAnimSyncProcessor.h"

#include "Animation/MassCharacterAnimLayerUtils.h"

#include "GameFramework/Character.h"
#include "MassCharacterAnimSyncInterface.h"
#include "MassCharacterAnimSyncFragments.h"
#include "MassCharacterDebug.h"
#include "MassCharacterFragments.h"
#include "MassCharacterProcessors.h"
#include "MassCharacterSubsystem.h"
#include "MassCharacterTypes.h"
#include "Mass/ExecutionContext.h"
#include "MassNetworkFragments.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationTypes.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "MassVisualizationComponent.h"
#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/BlendSpace.h"
#include "Components/InstancedSkinnedMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCharacterActorAnimSyncProcessor)

namespace UE::Mass::Characters::AnimSync
{
#if WITH_MASSGAMEPLAY_DEBUG
	static void LogSyncDesc(const TCHAR* Direction, FMassEntityHandle Entity, const AActor* Actor, const FMassCharacterAnimSyncDesc& Desc)
	{
		UE_LOGF(LogMassCharacters, Verbose, "AnimSync %ls Entity=%ls Actor=%ls Seq=(%ls) Pos=%.2f",
			Direction,
			*Entity.DebugGetDescription(),
			*GetNameSafe(Actor),
			*GetNameSafe(Desc.AnimSequence.Get()),
			Desc.Position);
	}

	static void AddSyncDebugText(const UWorld* World, FMassEntityHandle Entity, const TCHAR* Label, const FMassCharacterAnimSyncDesc& Desc)
	{
		UMassCharacterDebugVisualizationProcessor::AddDebugText(World, Entity,
			UE::Mass::Characters::Debug::EMassCharacterDebugCategory::Animation,
			FString::Printf(TEXT("Sync %ls: Seq=%ls Pos=%.2f"),
				Label,
				*GetNameSafe(Desc.AnimSequence.Get()),
				Desc.Position));
	}

	static void LogBlendSpaceLayers(const TCHAR* Direction, FMassEntityHandle Entity, const AActor* Actor, TConstArrayView<FMassCharacterBlendSpaceSyncDesc> Layers)
	{
		for (int32 LayerIdx = 0; LayerIdx < Layers.Num(); ++LayerIdx)
		{
			const FMassCharacterBlendSpaceSyncDesc& Layer = Layers[LayerIdx];
			UE_LOGF(LogMassCharacters, Verbose, "AnimSync %ls Entity=%ls Actor=%ls BS[%d] L=%d BS=(%ls) Blend=(%.2f,%.2f) Pos=%.4f",
				Direction,
				*Entity.DebugGetDescription(),
				*GetNameSafe(Actor),
				LayerIdx, Layer.LayerIndex,
				*GetNameSafe(Layer.BlendSpace.Get()),
				Layer.BlendPosition.X, Layer.BlendPosition.Y,
				Layer.Position);
		}
	}

	static void AddBlendSpaceDebugText(const UWorld* World, FMassEntityHandle Entity, const TCHAR* Label, TConstArrayView<FMassCharacterBlendSpaceSyncDesc> Layers)
	{
		for (int32 LayerIdx = 0; LayerIdx < Layers.Num(); ++LayerIdx)
		{
			const FMassCharacterBlendSpaceSyncDesc& Layer = Layers[LayerIdx];
			UMassCharacterDebugVisualizationProcessor::AddDebugText(World, Entity,
				UE::Mass::Characters::Debug::EMassCharacterDebugCategory::Animation,
				FString::Printf(TEXT("Sync %ls BS[%d]: L=%d BS=%ls Blend=(%.2f,%.2f) Pos=%.4f"),
					Label, LayerIdx, Layer.LayerIndex,
					*GetNameSafe(Layer.BlendSpace.Get()),
					Layer.BlendPosition.X, Layer.BlendPosition.Y,
					Layer.Position));
		}
	}

	static void LogManualLayers(const TCHAR* Direction, FMassEntityHandle Entity, const AActor* Actor, TConstArrayView<FMassCharacterManualSyncDesc> Layers)
	{
		for (int32 LayerIdx = 0; LayerIdx < Layers.Num(); ++LayerIdx)
		{
			const FMassCharacterManualSyncDesc& Layer = Layers[LayerIdx];
			UE_LOGF(LogMassCharacters, Verbose, "AnimSync %ls Entity=%ls Actor=%ls Manual[%d] L=%d Seq=(%ls) Pos=%.4f",
				Direction,
				*Entity.DebugGetDescription(),
				*GetNameSafe(Actor),
				LayerIdx, Layer.LayerIndex,
				*GetNameSafe(Layer.AnimSequence.Get()),
				Layer.Position);
		}
	}

	static void AddManualDebugText(const UWorld* World, FMassEntityHandle Entity, const TCHAR* Label, TConstArrayView<FMassCharacterManualSyncDesc> Layers)
	{
		for (int32 LayerIdx = 0; LayerIdx < Layers.Num(); ++LayerIdx)
		{
			const FMassCharacterManualSyncDesc& Layer = Layers[LayerIdx];
			UMassCharacterDebugVisualizationProcessor::AddDebugText(World, Entity,
				UE::Mass::Characters::Debug::EMassCharacterDebugCategory::Animation,
				FString::Printf(TEXT("Sync %ls Manual[%d]: L=%d Seq=%ls Pos=%.4f"),
					Label, LayerIdx, Layer.LayerIndex,
					*GetNameSafe(Layer.AnimSequence.Get()),
					Layer.Position));
		}
	}
#endif // WITH_MASSGAMEPLAY_DEBUG
} // UE::Mass::Characters::AnimSync

UMassCharacterActorAnimSyncProcessor::UMassCharacterActorAnimSyncProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Standalone);

	bAutoRegisterWithProcessingPhases = true;

	ProcessingPhase = EMassProcessingPhase::PrePhysics;

	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CharacterVisualization;

	// Must run after the client-side ISKM animation copier so fragment data is current.
	ExecutionOrder.ExecuteAfter.Add(UMassCharacterInstancedAnimationProcessor::StaticClass()->GetFName());

	// Must run after the InstanceProcessor sets up actor references in FMassActorFragment.
	ExecutionOrder.ExecuteAfter.Add(UMassCharacterInstanceProcessor::StaticClass()->GetFName());

	// Must run before the Representation group consumes animation fragment data.
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::Representation);
	ExecutionOrder.ExecuteBefore.Add(UE::Mass::ProcessorGroupNames::VisualizationProcessing);

	// Blueprint interface dispatch is not thread-safe.
	bRequiresGameThreadExecution = true;
}

void UMassCharacterActorAnimSyncProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassRepresentationAnimationFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassCharacterVisualizationFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassNetworkIDFragment>(EMassFragmentAccess::ReadOnly);

	EntityQuery.AddRequirement<FMassRepresentationAnimationBlendSpaceLayersFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassRepresentationAnimationManualLayersFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);

	EntityQuery.AddConstSharedRequirement<FMassCharacterAnimSyncParameters>(EMassFragmentPresence::All);

	EntityQuery.AddSubsystemRequirement<UMassCharacterSubsystem>(EMassFragmentAccess::ReadOnly);
}

void UMassCharacterActorAnimSyncProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [](FMassExecutionContext& Context)
	{
		const TConstArrayView<FMassRepresentationFragment> RepresentationList = Context.GetFragmentView<FMassRepresentationFragment>();
		const TConstArrayView<FMassCharacterVisualizationFragment> VisualizationList = Context.GetFragmentView<FMassCharacterVisualizationFragment>();

		const TConstArrayView<FMassNetworkIDFragment> NetIDList = Context.GetFragmentView<FMassNetworkIDFragment>();

		const TArrayView<FMassRepresentationAnimationFragment> AnimDataList = Context.GetMutableFragmentView<FMassRepresentationAnimationFragment>();

		// Cache the VizComp once per chunk for resolved anim state lookup on swap frames.
		const UMassCharacterSubsystem* CharacterSubsystem = Context.GetSubsystem<UMassCharacterSubsystem>();
		if (!CharacterSubsystem)
		{
			return;
		}
		UMassVisualizationComponent* VizComp = CharacterSubsystem->GetVisualizationComponent();
		if (!VizComp)
		{
			return;
		}

		const UAnimSequenceTransformProviderDataInstance* CachedASTPDI = nullptr;
		const FMassInstancedSkinnedMeshComponentSharedData* CachedSharedData = nullptr;

		// TODO: Get ASTP sequences directly instead of walking through LOD ranges and shared data.
		TConstArrayView<FAnimSequenceTransformProviderSequence> ASTSequences;
		TConstArrayView<FAnimSequenceTransformProviderBlendSpace> ASTBlendSpaces;
		FMassInstancedSkinnedMeshInfoArrayView InfoView = VizComp->GetMutableInstanceVisualInfos();
		int32 CachedVizIndex = INDEX_NONE;

		// Remap table for sequences not in the ASTP list.
		const FMassCharacterAnimSyncParameters& SyncParams = Context.GetConstSharedFragment<FMassCharacterAnimSyncParameters>();

		auto FindSequenceIndex = [&ASTSequences, &SyncParams](const UAnimSequence* InSequence) -> int32
		{
			if (!InSequence)
			{
				return INDEX_NONE;
			}
			// Check override map first so it can remap sequences to different slots.
			if (const int32* OverrideIndex = SyncParams.AnimSequenceToIndexOverrides.Find(InSequence))
			{
				return *OverrideIndex;
			}
			for (int32 Index = 0; Index < ASTSequences.Num(); ++Index)
			{
				if (ASTSequences[Index].Sequence.Get() == InSequence)
				{
					return Index;
				}
			}
			return INDEX_NONE;
		};

		auto FindBlendSpaceIndex = [&ASTBlendSpaces](const UBlendSpace* InBlendSpace) -> int32
		{
			if (!InBlendSpace)
			{
				return INDEX_NONE;
			}
			for (int32 Index = 0; Index < ASTBlendSpaces.Num(); ++Index)
			{
				if (ASTBlendSpaces[Index].BlendSpace.Get() == InBlendSpace)
				{
					return Index;
				}
			}
			return INDEX_NONE;
		};

		// Optional layer fragment views.
		const TArrayView<FMassRepresentationAnimationBlendSpaceLayersFragment> BlendSpaceLayersList = Context.GetMutableFragmentView<FMassRepresentationAnimationBlendSpaceLayersFragment>();
		const TArrayView<FMassRepresentationAnimationManualLayersFragment> ManualLayersList = Context.GetMutableFragmentView<FMassRepresentationAnimationManualLayersFragment>();
		const bool bHasBlendSpaceLayers = BlendSpaceLayersList.Num() > 0;
		const bool bHasManualLayers = ManualLayersList.Num() > 0;

		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FMassNetworkIDFragment& NetIDFragment = NetIDList[EntityIt];
			const FMassRepresentationFragment& Representation = RepresentationList[EntityIt];

			const bool bIsActorRep = UE::Mass::Representation::IsValidActorRepresentation(Representation.CurrentRepresentation);

			ACharacter* EntityActor = CharacterSubsystem->GetPawnForEntity(NetIDFragment.NetID);
			if (!EntityActor)
			{
				continue;
			}

			if (!EntityActor->GetClass()->ImplementsInterface(UMassCharacterAnimSyncInterface::StaticClass()))
			{
#if !UE_BUILD_SHIPPING
				static TSet<const UClass*> WarnedClasses;
				if (!WarnedClasses.Contains(EntityActor->GetClass()))
				{
					WarnedClasses.Add(EntityActor->GetClass());
					UE_LOGF(LogMassCharacters, Warning, "AnimSync: Actor %ls (class %ls) does not implement IMassCharacterAnimSyncInterface.",
						*GetNameSafe(EntityActor), *GetNameSafe(EntityActor->GetClass()));
				}
#endif
				continue;
			}

			// Resolve ASTP data per entity, caching to skip redundant lookups when handles match.
			const int32 VizIndex = VisualizationList[EntityIt].VisualizationHandle.ToIndex();
			if (VizIndex != CachedVizIndex)
			{
				CachedVizIndex = VizIndex;
				ASTSequences = {};
				ASTBlendSpaces = {};
				CachedASTPDI = nullptr;
				CachedSharedData = nullptr;

				if (InfoView.IsValidIndex(VizIndex))
				{
					FMassInstancedSkinnedMeshInfo& Info = InfoView[VizIndex];
					if (FMassLODInstancedSkinnedMeshSignificanceRange* Range = Info.GetLODSignificanceRange(0.0f))
					{
						if (Range->SkinnedMeshComponentRefs.Num() > 0 && Range->InstancedSkinnedMeshSharedDataPtr)
						{
							if (const FMassInstancedSkinnedMeshComponentSharedData* SharedData =
								Range->InstancedSkinnedMeshSharedDataPtr->GetDataForKey(Range->SkinnedMeshComponentRefs[0]))
							{
								if (const UInstancedSkinnedMeshComponent* ISKM = SharedData->GetInstancedSkinnedMeshComponent())
								{
									if (const UAnimSequenceTransformProviderDataInstance* ASTPDI = Cast<UAnimSequenceTransformProviderDataInstance>(ISKM->GetTransformProvider()))
									{
										CachedASTPDI = ASTPDI;
										ASTSequences = ASTPDI->GetSequences();
										ASTBlendSpaces = ASTPDI->GetBlendSpaces();
										CachedSharedData = SharedData;
									}
								}
							}
						}
					}
				}
			}

			if (!bIsActorRep)
			{
				// Entity is in ISKM but has a live Actor. Push current ISKM animation state
				// to the Actor every frame so the AnimBP is primed for a seamless swap.
				const FMassSkinnedMeshResolvedAnimState* State = VizComp->FindResolvedAnimState(Context.GetEntity(EntityIt));
				if (State)
				{
					FMassCharacterAnimSyncDesc Desc;
					Desc.AnimSequence = State->AnimSequence.Get();
					Desc.Position = State->Position;
					IMassCharacterAnimSyncInterface::Execute_SetMassCharacterAnimSyncDesc(EntityActor, Desc);
#if WITH_MASSGAMEPLAY_DEBUG
					UE::Mass::Characters::AnimSync::LogSyncDesc(TEXT("ISKM->Actor"), Context.GetEntity(EntityIt), EntityActor, Desc);
					UE::Mass::Characters::AnimSync::AddSyncDebugText(Context.GetWorld(), Context.GetEntity(EntityIt), TEXT("ISKM->Actor"), Desc);
#endif
				}

				if (State && CachedSharedData && CachedASTPDI)
				{
					// Only sync layers when we have a valid base sequence state.
					// Read position directly from the ASTPDI track.
					const FMassInstancedSkinnedMeshComponentSharedData::FEntityToTrackIdMap& TrackMap = CachedSharedData->GetEntityToTrackMap();
					Experimental::FHashElementId TrackElementId = TrackMap.FindId(Context.GetEntity(EntityIt));

					if (TrackElementId.IsValid())
					{
						const int32 TrackId = TrackMap.GetByElementId(TrackElementId).Value;

						// Sync blendspace layers: fragment -> actor.
						if (bHasBlendSpaceLayers)
						{
							FMassRepresentationAnimationBlendSpaceLayersFragment& AnimationBlendSpaceLayers = BlendSpaceLayersList[EntityIt];
							TArray<FMassCharacterBlendSpaceSyncDesc> SyncLayers;
							SyncLayers.Reserve(AnimationBlendSpaceLayers.BlendSpaceLayers.Num());

							for (const FMassBlendSpaceLayerData& Layer : AnimationBlendSpaceLayers.BlendSpaceLayers)
							{
								if (!ASTBlendSpaces.IsValidIndex(Layer.Data.BlendSpaceIndex))
								{
									continue;
								}

								FMassCharacterBlendSpaceSyncDesc& Entry = SyncLayers.AddDefaulted_GetRef();

								Entry.LayerIndex = Layer.LayerIndex;
								Entry.BlendPosition = CachedASTPDI->GetBlendSpacePosition(TrackId, Layer.LayerIndex);
								Entry.BlendSpace = ASTBlendSpaces[Layer.Data.BlendSpaceIndex].BlendSpace;
								Entry.Position = CachedASTPDI->GetPosition(TrackId, Layer.LayerIndex).SourcePosition;
							}

							IMassCharacterAnimSyncInterface::Execute_SetMassCharacterBlendSpaceSyncData(EntityActor, SyncLayers);

#if WITH_MASSGAMEPLAY_DEBUG
							UE::Mass::Characters::AnimSync::LogBlendSpaceLayers(TEXT("ISKM->Actor"), Context.GetEntity(EntityIt), EntityActor, SyncLayers);
							UE::Mass::Characters::AnimSync::AddBlendSpaceDebugText(Context.GetWorld(), Context.GetEntity(EntityIt), TEXT("ISKM->Actor"), SyncLayers);
#endif
						}

						// Sync manual layers: fragment -> actor.
						if (bHasManualLayers)
						{
							FMassRepresentationAnimationManualLayersFragment& AnimationManualLayers = ManualLayersList[EntityIt];

							TArray<FMassCharacterManualSyncDesc> SyncLayers;
							SyncLayers.Reserve(AnimationManualLayers.ManualLayers.Num());

							for (const FMassManualLayerData& Layer : AnimationManualLayers.ManualLayers)
							{
								if (!ASTSequences.IsValidIndex(Layer.Data.SequenceIndex))
								{
									continue;
								}

								FMassCharacterManualSyncDesc& Entry = SyncLayers.AddDefaulted_GetRef();

								Entry.LayerIndex = Layer.LayerIndex;
								Entry.AnimSequence = ASTSequences[Layer.Data.SequenceIndex].Sequence;

								if (Entry.AnimSequence)
								{
									Entry.Position = FMath::Wrap(CachedASTPDI->GetPosition(TrackId, Layer.LayerIndex).SourcePosition, 0.0f, Entry.AnimSequence->GetPlayLength());
								}
							}

							IMassCharacterAnimSyncInterface::Execute_SetMassCharacterManualSyncData(EntityActor, SyncLayers);
#if WITH_MASSGAMEPLAY_DEBUG
							UE::Mass::Characters::AnimSync::LogManualLayers(TEXT("ISKM->Actor"), Context.GetEntity(EntityIt), EntityActor, SyncLayers);
							UE::Mass::Characters::AnimSync::AddManualDebugText(Context.GetWorld(), Context.GetEntity(EntityIt), TEXT("ISKM->Actor"), SyncLayers);
#endif
						}
					}
				}
			}
			else
			{
				// Subsequent Actor frames (and Actor->ISKM swap frame).
				// Read current state from Actor, map the sequence back to an ASTP index,
				// and keep ISKM fragment data warm for a smooth transition back.
				// BlendTime is zero throughout: the Actor owns animation state, so the
				// ISKM should snap to the Actor's current position on takeover.
				FMassCharacterAnimSyncDesc Desc = IMassCharacterAnimSyncInterface::Execute_GetMassCharacterAnimSyncDesc(EntityActor);

				const int32 SequenceIndex = FindSequenceIndex(Desc.AnimSequence);
				if (SequenceIndex != INDEX_NONE)
				{
					FMassRepresentationAnimationFragment& AnimData = AnimDataList[EntityIt];

					AnimData.AnimData.SequenceIndex = SequenceIndex;
					AnimData.AnimData.Position = Desc.Position;
					AnimData.AnimData.BlendTime = 0.0f;
				}

				// Sync blendspace layers: actor -> fragment.
				if (bHasBlendSpaceLayers)
				{
					TArray<FMassCharacterBlendSpaceSyncDesc> ActorLayers = IMassCharacterAnimSyncInterface::Execute_GetMassCharacterBlendSpaceSyncData(EntityActor);

					if (!ActorLayers.IsEmpty())
					{
						TArray<FMassBlendSpaceLayerData, TInlineAllocator<1>>& DstLayers = BlendSpaceLayersList[EntityIt].BlendSpaceLayers;

						// Each reported layer is addressed by index, so layers the actor does not report keep
						// whatever their owners wrote.
						for (const FMassCharacterBlendSpaceSyncDesc& Entry : ActorLayers)
						{
							const int32 BSIndex = FindBlendSpaceIndex(Entry.BlendSpace);
							if (BSIndex != INDEX_NONE)
							{
								FMassBlendSpaceLayerData& Layer =
									UE::MassCharacters::Layers::FindOrAddLayer(DstLayers, Entry.LayerIndex);
								// The sync desc carries no weight, so a layer the actor reports is one it wants
								// rendered. Layer weight defaults to zero, so this has to be explicit.
								Layer.SetWeight(1.0f);
								Layer.Data.BlendSpaceIndex = BSIndex;
								Layer.Data.BlendPosition = Entry.BlendPosition;
								Layer.Data.Position = Entry.Position;
								Layer.Data.BlendTime = 0.0f;
							}
						}
					}
				}

				// Sync manual layers: actor -> fragment.
				if (bHasManualLayers)
				{
					TArray<FMassCharacterManualSyncDesc> ActorLayers = IMassCharacterAnimSyncInterface::Execute_GetMassCharacterManualSyncData(EntityActor);

					if (!ActorLayers.IsEmpty())
					{
						FMassRepresentationAnimationManualLayersFragment& AnimationManualLayers = ManualLayersList[EntityIt];

						// Addressed by index for the same reason as the blend space path above.
						for (const FMassCharacterManualSyncDesc& Entry : ActorLayers)
						{
							const int32 SeqIdx = FindSequenceIndex(Entry.AnimSequence);
							if (SeqIdx != INDEX_NONE)
							{
								FMassManualLayerData& Layer = UE::MassCharacters::Layers::FindOrAddLayer(
									AnimationManualLayers.ManualLayers, Entry.LayerIndex);
								// The sync desc carries no weight, so a layer the actor reports is one it wants
								// rendered. Layer weight defaults to zero, so this has to be explicit.
								Layer.SetWeight(1.0f);
								Layer.Data.SequenceIndex = SeqIdx;
								Layer.Data.Position = Entry.Position;
								Layer.Data.BlendTime = 0.0f;
							}
						}
					}
				}
			}
		}
	});
}
