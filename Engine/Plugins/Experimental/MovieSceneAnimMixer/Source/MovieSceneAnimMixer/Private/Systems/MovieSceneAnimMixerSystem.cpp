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

		DefineImplicitPrerequisite(GetClass(), UMovieSceneEntityGroupingSystem::StaticClass());
		DefineImplicitPrerequisite(GetClass(), UMovieScenePropertyInstantiatorSystem::StaticClass());
		DefineImplicitPrerequisite(GetClass(), UMovieSceneInterrogatedPropertyInstantiatorSystem::StaticClass());
		DefineImplicitPrerequisite(UMovieSceneGenericBoundObjectInstantiator::StaticClass(), GetClass());
		DefineImplicitPrerequisite(UMovieSceneBoundSceneComponentInstantiator::StaticClass(), GetClass());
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
		.ReadOptional(AnimMixerComponents->RootMotionType)
		.FilterAll({ BuiltInComponents->Tags.NeedsLink})
		.Iterate_PerEntity( &Linker->EntityManager,
		[this, &NewMixers, BuiltInComponents, AnimMixerComponents]
		(
			FMovieSceneEntityID EntityID,
			FObjectKey BoundObjectKey,
			TInstancedStruct<FMovieSceneMixedAnimationTarget>& Target,
			TSharedPtr<FAnimNextEvaluationTask> Task,
			int32 Priority,
			const ESwapRootBone* RootMotionType)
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
					NewEntry.RootMotionType = RootMotionType ? *RootMotionType : ESwapRootBone::SwapRootBone_None;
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
				.Add(AnimMixerComponents->RootMotionType, ESwapRootBone::SwapRootBone_None)
				.AddTag(BuiltInComponents->Tags.RestoreState) // TODO: For now we always restore state on the mixer when it gets unlinked.
				.CreateEntity(&Linker->EntityManager);
		}


		// ----------------------------------------------------------------------------------------------------------------------------------------
		// Step 4 - Update mixer entities, and remove stale ones
		TArray<FMovieSceneAnimMixerKey> StaleMixers;

		// Component mask for adding root motion support to mixers if necessary
		FComponentMask RootMotionMixerComponents;
		RootMotionMixerComponents.SetAll({
			BuiltInComponents->PropertyBinding,
			BuiltInComponents->BlenderType,
			TrackComponents->ComponentTransform.PropertyTag,
			BuiltInComponents->BoundObject, // The target of the root motion, to be filled in by the root motion system
			BuiltInComponents->BoundObjectKey,
			BuiltInComponents->Tags.AdditiveBlend, // We treat root motion as additive since it will be computed in component space.
			BuiltInComponents->DoubleResult[0],
			BuiltInComponents->DoubleResult[1],
			BuiltInComponents->DoubleResult[2],
			BuiltInComponents->DoubleResult[3],
			BuiltInComponents->DoubleResult[4],
			BuiltInComponents->DoubleResult[5],
			BuiltInComponents->DoubleResult[6],
			BuiltInComponents->DoubleResult[7],
			BuiltInComponents->DoubleResult[8],
			});

		for (const TPair<FMovieSceneAnimMixerKey, FMovieSceneAnimMixer>& MixerPair : Mixers)
		{
			ESwapRootBone RootMotionType = ESwapRootBone::SwapRootBone_None;
			const FMovieSceneAnimMixerEntry* MaxEntry = Algo::MaxElementBy(MixerPair.Value.Entries, [](const FMovieSceneAnimMixerEntry& Entry) { return Entry.RootMotionType; });
			if (MaxEntry)
			{
				RootMotionType = MaxEntry->RootMotionType;
			}

			bool bHasRootMotionComponent = Linker->EntityManager.GetEntityType(MixerPair.Value.MixerEntityID).Contains(TrackComponents->ComponentTransform.PropertyTag);

			if (MixerPair.Value.Entries.IsEmpty())
			{
				StaleMixers.Add(MixerPair.Key);
				Linker->EntityManager.AddComponent(MixerPair.Value.MixerEntityID, BuiltInComponents->Tags.NeedsUnlink, EEntityRecursion::Full);
			}
			else if (RootMotionType != ESwapRootBone::SwapRootBone_None) 
			{
				USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(MixerPair.Key.BoundObjectKey.ResolveObjectPtr());
				if (!SkeletalMeshComponent)
				{
					continue;
				}
				UObject* RootMotionTarget = SkeletalMeshComponent;
				if (RootMotionType == ESwapRootBone::SwapRootBone_Actor)
				{
					RootMotionTarget = SkeletalMeshComponent->GetOwner()->GetRootComponent();
				}
				// Update root motion type and add mixer components as necessary
				FTypelessMutation Mutation;
				Mutation.AddMask = RootMotionMixerComponents;
				FEntityBuilder()
					.Add(AnimMixerComponents->RootMotionType, RootMotionType)
					.Add(BuiltInComponents->PropertyBinding, FMovieScenePropertyBinding(TEXT("Transform"), TEXT("Transform")))
					.Add(BuiltInComponents->BlenderType, UMovieScenePiecewiseDoubleBlenderSystem::StaticClass())
					.Add(BuiltInComponents->BoundObject, RootMotionTarget)
					.Add(BuiltInComponents->BoundObjectKey, RootMotionTarget)
					.AddTagConditional(BuiltInComponents->Tags.NeedsLink, !bHasRootMotionComponent)
					.MutateExisting(&Linker->EntityManager, MixerPair.Value.MixerEntityID, Mutation);
			}
			else if (RootMotionType == ESwapRootBone::SwapRootBone_None && bHasRootMotionComponent)
			{
				// Remove the root motion mixer components, but add NeedsLink again to poke the transform system to remove this
				FTypelessMutation Mutation;
				Mutation.RemoveMask = RootMotionMixerComponents;
				FEntityBuilder()
					.AddTag(BuiltInComponents->Tags.NeedsLink)
					.MutateExisting(&Linker->EntityManager, MixerPair.Value.MixerEntityID, Mutation);
			}
		}
		Algo::ForEach(StaleMixers, [this](const FMovieSceneAnimMixerKey& MixerKey) { Mixers.Remove(MixerKey); });
	}
}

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

				// From lowest to highest priority, add the tasks to the program.
				// Each task either
				// a) Is self-contained, adding a single keyframe to the stack, in which case it will require a blend accumulation task afterwards
				// b) Relies on the already accumulated pose and outputs a fully mixed pose to the stack, in which case no additional blend accumulation task is required
				// Note that we assume here that the target will push some kind of 'base pose' to the VM before evaluating the task. This allows us to blend in/out from gameplay for example.
				for (const FMovieSceneAnimMixerEntry& MixerEntry : Mixer->Entries)
				{
					if (MixerEntry.EvalTask.IsValid())
					{
						Mixer->EvaluationProgram->AppendTaskPtr(MixerEntry.EvalTask);
						if (MixerEntry.bRequiresBlend)
						{
							if (MixerEntry.bAdditive)
							{
								// Add additive blend task.
								Mixer->EvaluationProgram->AppendTask(FAnimNextApplyAdditiveKeyframeTask::Make(MixerEntry.PoseWeight));
							}
							else
							{
								// Add absolute blend task
								Mixer->EvaluationProgram->AppendTask(FAnimNextBlendTwoKeyframesTask::Make(MixerEntry.PoseWeight));
							}
						}
					}
				}
			}
		}

		TObjectPtr<UMovieSceneAnimMixerSystem> System;
	};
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
	if (InTarget.GetScriptStruct() == FMovieSceneMixedAnimationTarget::StaticStruct())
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