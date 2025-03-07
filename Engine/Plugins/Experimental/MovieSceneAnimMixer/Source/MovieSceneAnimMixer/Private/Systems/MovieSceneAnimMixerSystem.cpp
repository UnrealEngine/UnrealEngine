// Copyright Epic Games, Inc. All Rights Reserved.

#include "Systems/MovieSceneAnimMixerSystem.h"

#include "EntitySystem/BuiltInComponentTypes.h"
#include "AnimMixerComponentTypes.h"
#include "EntitySystem/MovieSceneEntityIDs.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "EntitySystem/MovieSceneEntitySystemRunner.h"
#include "EntitySystem/MovieSceneEntitySystemTask.h"
#include "EntitySystem/MovieSceneBoundObjectInstantiator.h"
#include "EntitySystem/MovieSceneBoundSceneComponentInstantiator.h"
#include "EntitySystem/Interrogation/MovieSceneInterrogationLinker.h"
#include "EntitySystem/MovieSceneEntityMutations.h"
#include "MovieSceneTracksComponentTypes.h"

#include "Systems/WeightAndEasingEvaluatorSystem.h"
#include "Systems/MovieScenePiecewiseDoubleBlenderSystem.h"
#include "EvaluationVM/Tasks/ExecuteProgram.h"
#include "EvaluationVM/Tasks/BlendKeyframes.h"
#include "EvaluationVM/Tasks/ApplyAdditiveKeyframe.h"
#include "EvaluationVM/Tasks/NormalizeRotations.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/KeyframeState.h"
#include "EvaluationVM/EvaluationProgram.h"
#include "Algo/ForEach.h"
#include "Algo/MaxElement.h"
#include "Systems/MovieScenePropertyInstantiator.h"
#include "EntitySystem/Interrogation/MovieSceneInterrogatedPropertyInstantiator.h"
#include "UObject/Object.h"
#include "EntitySystem/MovieSceneEntityGroupingSystem.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Component/AnimNextComponent.h"
#include "Systems/MovieSceneAnimInstanceTargetSystem.h"
#include "Systems/MovieSceneAnimNextTargetSystem.h"
#include "Systems/MovieSceneAnimBlueprintTargetSystem.h"
#include "AnimSubsystem_SequencerMixer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneAnimMixerSystem)


namespace UE::MovieScene
{
	struct FUpdateTaskEntities
	{
		FUpdateTaskEntities(UMovieSceneAnimMixerSystem* InSystem)
			:System(InSystem)

		{

		}
		void ForEachEntity(FMovieSceneEntityID EntityID,
			FObjectKey BoundObjectKey,
			const TInstancedStruct<FMovieSceneMixedAnimationTarget>& Target,
			TSharedPtr<FAnimNextEvaluationTask> Task,
			const double* WeightAndEasings) const
		{
			FMovieSceneAnimMixerKey Key({ BoundObjectKey, Target });
			if (FMovieSceneAnimMixer* Mixer = System->Mixers.Find(Key))
			{
				// Find the entry in question
				if (FMovieSceneAnimMixerEntry* Entry = Mixer->Entries.FindByPredicate([EntityID](const FMovieSceneAnimMixerEntry& TestEntry) { return TestEntry.EntityID == EntityID; }))
				{
					Entry->EvalTask = Task;
					Entry->PoseWeight = WeightAndEasings ? *WeightAndEasings : 1.0;
				}
			}
		}

		TObjectPtr<UMovieSceneAnimMixerSystem> System;
	};

	struct FEvaluateAnimMixers
	{
		FEvaluateAnimMixers(UMovieSceneAnimMixerSystem* InSystem)
			:System(InSystem)
		{

		}

		void ForEachEntity(FMovieSceneEntityID EntityID,
			FObjectComponent MeshComponent,
			const TInstancedStruct<FMovieSceneMixedAnimationTarget>& Target,
			TSharedPtr<FAnimNextEvaluationTask>& MixerTask) const
		{
			if (FMovieSceneAnimMixer* Mixer = System->Mixers.Find(FMovieSceneAnimMixerKey({ MeshComponent.GetObject(), Target })))
			{
				// Create a new eval program
				Mixer->EvaluationProgram = MakeShared<UE::AnimNext::FEvaluationProgram>();

				if (!MixerTask.IsValid())
				{
					MixerTask = MakeShared<FAnimNextExecuteProgramTask>();
				}
				TSharedPtr<FAnimNextExecuteProgramTask> EvalProgramTask = StaticCastSharedPtr<FAnimNextExecuteProgramTask>(MixerTask);
				EvalProgramTask->Program = Mixer->EvaluationProgram;

				// From lowest to highest priority, add the tasks to the program, grouped by their priority.
				// Tasks within the same priority are blending using a weighted average, which is then collapsed into a single pose, and blended with the
				//      subsequnt priority based on its total accumulated PoseWeight.
				//
				// For example, 5 animations with a structure of:
				// Priority 0: (A, w:0.5), (B, w:0.5), (C, w:0.5)
				// Priority 2: (D, w:0.25), (E, w:0.5)
				//
				// Would result in a blend stack equivalent to the following operation:
				// P1 = A*(0.5/1.5) + B*(0.5/1.5) + C(0.5/1.5)
				// P2 = D*(0.25/0.75) + B*(0.5/0.75)
				//
				// FinalPose = (0.25*P1) + (0.75*P2)
				//
				// Note that we assume here that the target will push some kind of 'base pose' to the VM before evaluating the task. This allows us to blend in/out from gameplay for example.

				int32 LastAbsoluteBlendPriority = MIN_int32;
				float AccumulatedAbsoluteBlendPriortyGroupWeight = 0.f;

				const int32 NumMixerEntries = Mixer->Entries.Num();

				// Function that performs a lookahead accumulation of the total number of absolute weights for the specified start index's priority,
				//  and returns a value indicating whether the entries need a separate blend stack (true) or whether they can be blended as a single operation
				auto LookaheadComputeAccumulatedWeight = [&Mixer, NumMixerEntries](int32 StartAtIndex, int32 Priority, float& OutAccumulatedWeight) -> bool
				{
					int32 NumAbsoluteBlends = 0;
					int32 NumSkippedBlends = 0;
					float AccumulatedWeight = 0.f;
					for (int32 NextIndex = StartAtIndex; NextIndex < NumMixerEntries; ++NextIndex)
					{
						const FMovieSceneAnimMixerEntry& NextMixerEntry = Mixer->Entries[NextIndex];
						if (NextMixerEntry.Priority != Priority || NextMixerEntry.bAdditive)
						{
							break;
						}
						else if (NextMixerEntry.bRequiresBlend && !NextMixerEntry.bAdditive)
						{
							if (!FMath::IsNearlyEqual(AccumulatedWeight, AccumulatedWeight + NextMixerEntry.PoseWeight, KINDA_SMALL_NUMBER))
							{
								++NumAbsoluteBlends;
								AccumulatedWeight += NextMixerEntry.PoseWeight;
							}
							else
							{
								++NumSkippedBlends;
							}
						}
					}

					// When skipping blends, the accumulated weight still needs to be factored in for the absolute blends that aren't skipped,
					// so if the total is greater than one, use a separate blend stack, and the accumulated weight.
					if (NumAbsoluteBlends + NumSkippedBlends > 1 && !FMath::IsNearlyZero(AccumulatedWeight, KINDA_SMALL_NUMBER))
					{
						OutAccumulatedWeight = AccumulatedWeight;
						return true;
					}
					return false;
				};

				for (int32 Index = 0; Index < NumMixerEntries; )
				{
					const int32 Priority = Mixer->Entries[Index].Priority;

					// Recompute the accumulated weights for this priority group
					float AccumulatedPriorityWeight = 1.f;
					// If there is more than one pose in this priority with an absolute weight, we need to blend those together using a weighted average before applying additives and blending with the next priority or the base pose
					const bool bNeedsSeparateWeightStack = LookaheadComputeAccumulatedWeight(Index, Priority, AccumulatedPriorityWeight);

					bool bIsFirstAbsoluteBlend = true;
					for ( ; Index < NumMixerEntries; ++Index)
					{
						const FMovieSceneAnimMixerEntry& MixerEntry = Mixer->Entries[Index];
						if (MixerEntry.Priority != Priority)
						{
							// Break and continue with the outer loop
							break;
						}

						if (!MixerEntry.EvalTask.IsValid())
						{
							continue;
						}

						if (bNeedsSeparateWeightStack && FMath::IsNearlyZero(MixerEntry.PoseWeight, KINDA_SMALL_NUMBER))
						{
							continue;
						}

						// Evaluate the pose itself
						Mixer->EvaluationProgram->AppendTaskPtr(MixerEntry.EvalTask);

						if (Mixer->RootMotion && MixerEntry.RootMotionSettings && MixerEntry.RootMotionSettings->RootMotionSpace == EMovieSceneRootMotionSpace::AnimationSpace)
						{
							// Need to convert root motion attribute to world space for blending, insert task to do that
							Mixer->EvaluationProgram->AppendTask(FAnimNextConvertRootMotionToWorldSpaceTask::Make(Mixer->RootMotion));
						}

						if (MixerEntry.bRequiresBlend)
						{
							if (MixerEntry.bAdditive)
							{
								// Add additive blend task.
								Mixer->EvaluationProgram->AppendTask(FAnimNextApplyAdditiveKeyframeTask::Make(MixerEntry.PoseWeight));
							}
							else if (bNeedsSeparateWeightStack)
							{
								// Add absolute blend task. The first absolute task within a priority level needs to overwrite the pose with its weighted average,
								//     subsequent poses are added to this. This in effect leaves us with a single pose on the stack at the end of this priority level
								//     that includes the weighted average of all absolutes within this priority level, plus all absolutes
								if (bIsFirstAbsoluteBlend)
								{
									bIsFirstAbsoluteBlend = false;
									Mixer->EvaluationProgram->AppendTask(FAnimNextBlendOverwriteKeyframeWithScaleTask::Make(MixerEntry.PoseWeight / AccumulatedPriorityWeight));
								}
								else
								{
									Mixer->EvaluationProgram->AppendTask(FMovieSceneAccumulateAbsoluteBlendTask::Make(MixerEntry.PoseWeight / AccumulatedPriorityWeight));
								}
							}
							else
							{
								Mixer->EvaluationProgram->AppendTask(FAnimNextBlendTwoKeyframesTask::Make(MixerEntry.PoseWeight));
							}
						}
					}
					// If we have a previous amount to blend with the last priority, add the tasks to ensure that happens
					if (bNeedsSeparateWeightStack)
					{
						Mixer->EvaluationProgram->AppendTask(FAnimNextNormalizeKeyframeRotationsTask());

						// For now we always blend weighted averages with the next pose with a weight of 1.
						//    Ultimately this should be controlled by its own weight within an anim mixer layer track.
						constexpr float WeightedAverageBlendWeight = 1.f;
						Mixer->EvaluationProgram->AppendTask(FAnimNextBlendTwoKeyframesTask::Make(WeightedAverageBlendWeight));
					}
				}

				if (Mixer->RootMotion)
				{
					// Add task to store the final root motion result
					Mixer->EvaluationProgram->AppendTask(FAnimNextStoreRootTransformTask::Make(Mixer->RootMotion));
				}
			}
		}

		TObjectPtr<UMovieSceneAnimMixerSystem> System;
	};
}

FMovieSceneAccumulateAbsoluteBlendTask FMovieSceneAccumulateAbsoluteBlendTask::Make(float ScaleFactor)
{
	FMovieSceneAccumulateAbsoluteBlendTask Task;
	Task.ScaleFactor = ScaleFactor;

	return Task;
}

void FMovieSceneAccumulateAbsoluteBlendTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	using namespace UE::AnimNext;

	// Pop our top two poses, we'll re-use the top keyframe for our result

	TUniquePtr<FKeyframeState> KeyframeA;
	if (!VM.PopValue(KEYFRAME_STACK_NAME, KeyframeA))
	{
		// We have no inputs, nothing to do
		return;
	}

	TUniquePtr<FKeyframeState> KeyframeB;
	if (!VM.PopValue(KEYFRAME_STACK_NAME, KeyframeB))
	{
		// We have a single input, leave it on top of the stack
		VM.PushValue(KEYFRAME_STACK_NAME, MoveTemp(KeyframeB));
		return;
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Bones))
	{
		check(KeyframeA->Pose.GetNumBones() == KeyframeB->Pose.GetNumBones());

		BlendAddWithScale(KeyframeB->Pose.LocalTransforms.GetView(), KeyframeA->Pose.LocalTransforms.GetConstView(), ScaleFactor);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Curves))
	{
		KeyframeB->Curves.Accumulate(KeyframeA->Curves, ScaleFactor);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Attributes))
	{
		UE::Anim::Attributes::AccumulateAttributes(KeyframeA->Attributes, KeyframeB->Attributes, ScaleFactor, AAT_None);
	}

	VM.PushValue(KEYFRAME_STACK_NAME, MoveTemp(KeyframeB));
}

UMovieSceneAnimMixerSystem::UMovieSceneAnimMixerSystem(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	using namespace UE::MovieScene;

	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();
	RelevantComponent = AnimMixerComponents->Task;
	Phase = ESystemPhase::Instantiation | ESystemPhase::Scheduling;
	SystemCategories = EEntitySystemCategory::BlenderSystems;

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();

		DefineImplicitPrerequisite(UMovieSceneGenericBoundObjectInstantiator::StaticClass(), GetClass());
		DefineImplicitPrerequisite(UMovieSceneBoundSceneComponentInstantiator::StaticClass(), GetClass());
		DefineImplicitPrerequisite(UWeightAndEasingEvaluatorSystem::StaticClass(), GetClass());
		DefineComponentConsumer(GetClass(), BuiltInComponents->BoundObjectKey);
		DefineComponentConsumer(GetClass(), BuiltInComponents->BoundObject);
		DefineComponentConsumer(GetClass(), AnimMixerComponents->Task);
		DefineComponentConsumer(GetClass(), AnimMixerComponents->Target);
		DefineComponentConsumer(GetClass(), AnimMixerComponents->Priority);
		DefineComponentProducer(GetClass(), AnimMixerComponents->MixerTask);
	}
}

void UMovieSceneAnimMixerSystem::OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents)
{
	using namespace UE::MovieScene;

	TSharedRef<FMovieSceneEntitySystemRunner> Runner = Linker->GetRunner();

	if (Runner->GetCurrentPhase() == ESystemPhase::Instantiation)
	{
		FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
		FMovieSceneTracksComponentTypes* TrackComponents = FMovieSceneTracksComponentTypes::Get();
		FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

		// ----------------------------------------------------------------------------------------------------------------------------------------
		// Step 1 - Remove expired mixer entries.

		FEntityTaskBuilder()
			.ReadEntityIDs()
			.Read(BuiltInComponents->BoundObjectKey)
			.Read(AnimMixerComponents->Target)
			.FilterAll({ BuiltInComponents->Tags.NeedsUnlink, AnimMixerComponents->Task})
			.Iterate_PerEntity(&Linker->EntityManager, [this](FMovieSceneEntityID EntityID, FObjectKey BoundObjectKey, const TInstancedStruct<FMovieSceneMixedAnimationTarget>& Target)
				{
					if (FMovieSceneAnimMixer* Mixer = Mixers.Find(FMovieSceneAnimMixerKey({ BoundObjectKey, Target })))
					{
						Mixer->Entries.RemoveAll([&EntityID](const FMovieSceneAnimMixerEntry& Entry) { return Entry.EntityID == EntityID;});
					}
				});

		// ----------------------------------------------------------------------------------------------------------------------------------------
		// Step 2 - Create new mixer entries for new anim tasks, gathering any new mixer entities that need to be created
		TArray<FMovieSceneAnimMixerKey> NewMixers;

		FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(BuiltInComponents->BoundObjectKey)
		.Write(AnimMixerComponents->Target)
		.Read(AnimMixerComponents->Task)
		.Read(AnimMixerComponents->Priority)
		.ReadOptional(AnimMixerComponents->RootMotionSettings)
		.FilterAll({ BuiltInComponents->Tags.NeedsLink})
		.Iterate_PerEntity( &Linker->EntityManager,
		[this, &NewMixers, BuiltInComponents, AnimMixerComponents]
		(
			FMovieSceneEntityID EntityID,
			FObjectKey BoundObjectKey,
			TInstancedStruct<FMovieSceneMixedAnimationTarget>& Target,
			TSharedPtr<FAnimNextEvaluationTask> Task,
			int32 Priority,
			const FMovieSceneRootMotionSettings* RootMotionSettings)
			{
				// For new entities, we 'resolve' the animation target so if 'Automatic' is picked we choose the right one automatically.
				Target = ResolveAnimationTarget(BoundObjectKey, Target);
				FMovieSceneAnimMixerKey Key({ BoundObjectKey, Target });
				FMovieSceneAnimMixer* Mixer = Mixers.Find(Key);
				if (!Mixer)
				{
					Mixer = &Mixers.Add({ Key, FMovieSceneAnimMixer()});
					NewMixers.Add(Key);
				}
				if (Mixer)
				{
					checkSlow(!Mixer->Entries.ContainsByPredicate([EntityID](const FMovieSceneAnimMixerEntry& Entry) { return Entry.EntityID == EntityID;}));
					
					const FComponentMask& Type = Linker->EntityManager.GetEntityType(EntityID);
					FMovieSceneAnimMixerEntry NewEntry;
					NewEntry.EntityID = EntityID;
					NewEntry.EvalTask = Task;
					NewEntry.Priority = Priority;
					NewEntry.PoseWeight = 0;
					if (RootMotionSettings)
					{
						NewEntry.RootMotionSettings = *RootMotionSettings;
					}
					NewEntry.bAdditive = Type.ContainsAny({BuiltInComponents->Tags.AdditiveBlend, BuiltInComponents->Tags.AdditiveFromBaseBlend});
					NewEntry.bRequiresBlend = Type.Contains(AnimMixerComponents->Tags.RequiresBlending);
					int32 EntryIndex = Algo::LowerBound(Mixer->Entries, NewEntry);
					Mixer->Entries.Insert(NewEntry, EntryIndex);
				}
			});

		// ----------------------------------------------------------------------------------------------------------------------------------------
		// Step 3 - Create new mixer entities
		for (FMovieSceneAnimMixerKey NewMixerKey : NewMixers)
		{
			FMovieSceneAnimMixer& NewMixer = Mixers.FindChecked(NewMixerKey);
			NewMixer.MixerEntityID = FEntityBuilder()
				.Add(AnimMixerComponents->MeshComponent, FObjectComponent::Weak(NewMixerKey.BoundObjectKey.ResolveObjectPtr()))
				.Add(AnimMixerComponents->Target, NewMixerKey.Target)
				.Add(AnimMixerComponents->MixerTask, nullptr)
				.AddTag(BuiltInComponents->Tags.RestoreState) // TODO: For now we always restore state on the mixer when it gets unlinked.
				.CreateEntity(&Linker->EntityManager);
		}


		// ----------------------------------------------------------------------------------------------------------------------------------------
		// Step 4 - Update mixer entities, and remove stale ones. 
		// We also add/remove root motion components from the mixer entities depending on the entries present in them.
		TArray<FMovieSceneAnimMixerKey> StaleMixers;
		TArray<FObjectKey> StaleRootMotion;
		TArray<TSharedPtr<FMovieSceneMixerRootMotionComponentData>> NewRootMotion;
		for (TPair<FMovieSceneAnimMixerKey, FMovieSceneAnimMixer>& MixerPair : Mixers)
		{
			ESwapRootBone SwapRootBone = ESwapRootBone::SwapRootBone_None;
			FMovieSceneAnimMixer& Mixer = MixerPair.Value;
			const FMovieSceneAnimMixerEntry* MaxEntry = Algo::MaxElementBy(Mixer.Entries, [](const FMovieSceneAnimMixerEntry& Entry) { return Entry.RootMotionSettings ? Entry.RootMotionSettings->SwapRootBone : ESwapRootBone::SwapRootBone_None; });
			if (MaxEntry)
			{
				SwapRootBone = MaxEntry->RootMotionSettings ? MaxEntry->RootMotionSettings->SwapRootBone : ESwapRootBone::SwapRootBone_None;
			}

			bool bHasRootMotionComponent = Linker->EntityManager.GetEntityType(Mixer.MixerEntityID).Contains(AnimMixerComponents->MixerRootMotion);

			if (Mixer.Entries.IsEmpty())
			{
				StaleMixers.Add(MixerPair.Key);
				Linker->EntityManager.AddComponent(Mixer.MixerEntityID, BuiltInComponents->Tags.NeedsUnlink, EEntityRecursion::Full);
			}
			else if (SwapRootBone != ESwapRootBone::SwapRootBone_None)
			{
				if (!Mixer.RootMotion.IsValid())
				{
					Mixer.RootMotion = MakeShared<FMovieSceneMixerRootMotionComponentData>();
				}
				Mixer.RootMotion->MixerEntityID = Mixer.MixerEntityID;
				
				// Ensure actor matches
				USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(MixerPair.Key.BoundObjectKey.ResolveObjectPtr());
				USceneComponent* RootMotionTarget = SkeletalMeshComponent;
				if (SwapRootBone == ESwapRootBone::SwapRootBone_Actor)
				{
					RootMotionTarget = SkeletalMeshComponent ? SkeletalMeshComponent->GetOwner()->GetRootComponent() : nullptr;
				}
				Mixer.RootMotion->Target = RootMotionTarget;

				if (Mixer.RootMotion->Target.IsValid() && !bHasRootMotionComponent)
				{ 
					// Add this root motion to the mixer entity
					FEntityBuilder()
						.Add(AnimMixerComponents->MixerRootMotion, Mixer.RootMotion)
						.AddTag(BuiltInComponents->Tags.NeedsLink)
						.MutateExisting(&Linker->EntityManager, Mixer.MixerEntityID);
				}
			}
			else if (SwapRootBone == ESwapRootBone::SwapRootBone_None && bHasRootMotionComponent)
			{
				Mixer.RootMotion = nullptr;

				// Remove root motion from the mixer entity
				FTypelessMutation Mutation;
				Mutation.Remove({ AnimMixerComponents->MixerRootMotion });
				FEntityBuilder()
					.AddTag(BuiltInComponents->Tags.NeedsLink)
					.MutateExisting(&Linker->EntityManager, Mixer.MixerEntityID, Mutation);
			}
		}

		// Remove stale mixers
		Algo::ForEach(StaleMixers, [this](const FMovieSceneAnimMixerKey& MixerKey) { Mixers.Remove(MixerKey); });
	}
}

void UMovieSceneAnimMixerSystem::OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler)
{
	using namespace UE::MovieScene;

	FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	FMovieSceneTracksComponentTypes* TrackComponents = FMovieSceneTracksComponentTypes::Get();
	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	// TODO: We should be able to optimize here if we figure out which tasks won't contribute to the final pose. This should be doable 
	// with a little extra API and pre-examination of per-bone blend weights, etc.

	// Update mixer entry tasks- todo this is slow with the current data hierarchy
	// Maybe we want a flat map of entity id to entry, and then put indices into that into the mixer or something similar.
	FTaskID UpdateTask = FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(BuiltInComponents->BoundObjectKey)
		.Read(AnimMixerComponents->Target)
		.Read(AnimMixerComponents->Task)
		.ReadOptional(BuiltInComponents->WeightAndEasingResult)
		.FilterNone({BuiltInComponents->Tags.NeedsUnlink})
		.Schedule_PerEntity<FUpdateTaskEntities>(&Linker->EntityManager, TaskScheduler, this );


	// For each mixer, build the evaluation program task list.
	FTaskID MixTask = FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(AnimMixerComponents->MeshComponent)
		.Read(AnimMixerComponents->Target)
		.Write(AnimMixerComponents->MixerTask)
		.FilterAll({ AnimMixerComponents->MixerTask })
		.Schedule_PerEntity<FEvaluateAnimMixers>(&Linker->EntityManager, TaskScheduler, this);

	TaskScheduler->AddPrerequisite(UpdateTask, MixTask);
}

void UMovieSceneAnimMixerSystem::OnCleanTaggedGarbage()
{
	using namespace UE::MovieScene;

	FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(BuiltInComponents->BoundObjectKey)
		.Read(AnimMixerComponents->Target)
		.FilterAll({ BuiltInComponents->Tags.NeedsUnlink, AnimMixerComponents->Task })
		.Iterate_PerEntity(&Linker->EntityManager, [this](FMovieSceneEntityID EntityID, FObjectKey BoundObjectKey, const TInstancedStruct<FMovieSceneMixedAnimationTarget>& Target)
			{
				if (FMovieSceneAnimMixer* Mixer = Mixers.Find(FMovieSceneAnimMixerKey({ BoundObjectKey, Target })))
				{
					Mixer->Entries.RemoveAll([&EntityID](const FMovieSceneAnimMixerEntry& Entry) { return Entry.EntityID == EntityID; });
				}
			});

	FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(AnimMixerComponents->MeshComponent)
		.Read(AnimMixerComponents->Target)
		.FilterAll({ BuiltInComponents->Tags.NeedsUnlink, AnimMixerComponents->MixerTask })
		.Iterate_PerEntity(&Linker->EntityManager, [this]
			(FMovieSceneEntityID EntityID,
			FObjectComponent MeshComponent,
			const TInstancedStruct<FMovieSceneMixedAnimationTarget>& Target)
			{
				Mixers.Remove(FMovieSceneAnimMixerKey({ MeshComponent.GetObject(), Target }));
			});
}

const TInstancedStruct<FMovieSceneMixedAnimationTarget> UMovieSceneAnimMixerSystem::ResolveAnimationTarget(FObjectKey ObjectKey, const TInstancedStruct<FMovieSceneMixedAnimationTarget> InTarget)
{
	// If user has selected the default 'automatic' target, attempt to choose one automatically for them.
	if (!InTarget.IsValid() || InTarget.GetScriptStruct() == FMovieSceneMixedAnimationTarget::StaticStruct())
	{
		if (UObject* Object = ObjectKey.ResolveObjectPtr())
		{
			USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(Object);
			UAnimNextComponent* AnimNextComponent = nullptr;
			if (!SkeletalMeshComponent)
			{
				if (AActor* Actor = Cast<AActor>(Object))
				{
					SkeletalMeshComponent = Actor->FindComponentByClass<USkeletalMeshComponent>();
					AnimNextComponent = SkeletalMeshComponent->GetOwner()->FindComponentByClass<UAnimNextComponent>();
				}
			}
			else 
			{
				AnimNextComponent = SkeletalMeshComponent->GetOwner()->FindComponentByClass<UAnimNextComponent>();
			}

			if (AnimNextComponent != nullptr && (!SkeletalMeshComponent || !SkeletalMeshComponent->bEnableAnimation))
			{
				// If we have an anim next component and the skeletal mesh component has animation disabled, default to anim next target
				return TInstancedStruct<FMovieSceneAnimNextInjectionTarget>::Make();
			}
			else if (SkeletalMeshComponent)
			{
				if (UAnimInstance* AnimInstance = SkeletalMeshComponent->GetAnimInstance())
				{
					if (const FAnimSubsystem_SequencerMixer* MixerSubsystem = AnimInstance->FindSubsystem<FAnimSubsystem_SequencerMixer>())
					{
						// We have an anim blueprint with sequencer mixer target node(s). Create a target using the default target name.
						return TInstancedStruct<FMovieSceneAnimBlueprintTarget>::Make();
					}
				}

				// Fallback to using a custom anim instance as the target
				return TInstancedStruct<FMovieSceneAnimInstanceTarget>::Make();
			}
		}
	}
	return InTarget;
}