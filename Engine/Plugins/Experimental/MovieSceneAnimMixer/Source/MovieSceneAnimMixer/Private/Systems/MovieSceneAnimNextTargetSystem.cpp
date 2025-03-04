// Copyright Epic Games, Inc. All Rights Reserved.

#include "Systems/MovieSceneAnimNextTargetSystem.h"

#include "EntitySystem/BuiltInComponentTypes.h"
#include "EntitySystem/Interrogation/MovieSceneInterrogationLinker.h"
#include "EntitySystem/MovieSceneEntityIDs.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "EntitySystem/MovieSceneEntitySystemRunner.h"
#include "EntitySystem/MovieSceneEntitySystemTask.h"
#include "MovieSceneTracksComponentTypes.h"

#include "Evaluation/PreAnimatedState/IMovieScenePreAnimatedStorage.h"
#include "Evaluation/PreAnimatedState/MovieScenePreAnimatedObjectStorage.h"
#include "Evaluation/PreAnimatedState/MovieScenePreAnimatedStorageID.h"
#include "Evaluation/PreAnimatedState/MovieScenePreAnimatedStorageID.inl"

#include "EvaluationVM/EvaluationTask.h"
#include "EvaluationVM/EvaluationProgram.h"
#include "EvaluationVM/EvaluationVM.h"
#include "GenerationTools.h"

#include "Systems/MovieSceneComponentTransformSystem.h"
#include "Systems/MovieSceneQuaternionInterpolationRotationSystem.h"
#include "Systems/MovieSceneObjectPropertySystem.h"
#include "EntitySystem/MovieScenePreAnimatedStateSystem.h"

#include "Animation/AnimationPoseData.h"
#include "BonePose.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "Systems/MovieSceneAnimMixerSystem.h"
#include "AnimMixerComponentTypes.h"

#include "Graph/AnimNext_LODPose.h"
#include "Injection/InjectionUtils.h"
#include "TraitInterfaces/IEvaluate.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneAnimNextTargetSystem)

namespace UE::MovieScene
{
	FName GSequencerDefaultAnimNextInjectionSite = NAME_None;
	FAutoConsoleVariableRef CVarDefaultAnimNextInjectionSite(
		TEXT("Sequencer.AnimNext.DefaultInjectionSite"),
		GSequencerDefaultAnimNextInjectionSite,
		TEXT("(Default: None) Specifies the default injection site name for Sequencer Anim Next Targets that is used when none is specified on the target itself."),
		ECVF_Default
	);

	/** Pre-animated state for skeletal animations */
	struct FPreAnimatedAnimNextState
	{
		// Handle to the injection request instance (used to uninject when animation done)
		UE::AnimNext::FInjectionRequestPtr InjectionHandle;

		TObjectPtr<UMovieSceneAnimNextTargetSystem> System;

		// Whether the anim next module started enabled or not.
		bool bAnimNextModuleEnabled = false;
	};

	/** Pre-animation traits for skeletal animations */
	struct FPreAnimatedAnimNextMixedSkeletalAnimationTraits : FBoundObjectPreAnimatedStateTraits
	{
		using KeyType = FObjectKey;
		using StorageType = FPreAnimatedAnimNextState;

		StorageType CachePreAnimatedValue(FObjectKey InKey)
		{
			check(false);
			return FPreAnimatedAnimNextState();
		}

		void RestorePreAnimatedValue(const KeyType& Object, StorageType& InOutCachedValue, const FRestoreStateParams& Params)
		{
			// Uninject
			if (InOutCachedValue.InjectionHandle.IsValid())
			{
				if (InOutCachedValue.System)
				{
					InOutCachedValue.System->CurrentTargets.RemoveAll([&InOutCachedValue](const FMovieSceneAnimNextTargetData& TargetData) { return TargetData.InjectionRequestHandle == InOutCachedValue.InjectionHandle;});
				}
				UE::AnimNext::FInjectionUtils::Uninject(InOutCachedValue.InjectionHandle);
			}

			// Reset the anim next module back to not being enabled if applicable
			if (!InOutCachedValue.bAnimNextModuleEnabled)
			{
				if (UAnimNextComponent* AnimNextComponent = Cast<UAnimNextComponent>(Object.ResolveObjectPtr()))
				{
					AnimNextComponent->SetEnabled(false);
				}
			}
		}
	};

	/** Pre-animation storage for anim next target */
	struct FPreAnimatedAnimNextMixedSkeletalAnimationStorage : TPreAnimatedStateStorage_ObjectTraits<FPreAnimatedAnimNextMixedSkeletalAnimationTraits>
	{
		static TAutoRegisterPreAnimatedStorageID<FPreAnimatedAnimNextMixedSkeletalAnimationStorage> StorageID;
	};

	TAutoRegisterPreAnimatedStorageID<FPreAnimatedAnimNextMixedSkeletalAnimationStorage> FPreAnimatedAnimNextMixedSkeletalAnimationStorage::StorageID;

	/** Task for evaluating and applying animation tasks */
	struct FEvaluateAnimNextTasks
	{
	private:

		UMovieSceneEntitySystemLinker* Linker;
		UMovieSceneAnimNextTargetSystem* System;

		TSharedPtr<FPreAnimatedAnimNextMixedSkeletalAnimationStorage> PreAnimatedStorage;

	public:

		FEvaluateAnimNextTasks(UMovieSceneEntitySystemLinker* InLinker, UMovieSceneAnimNextTargetSystem* InSystem)
			: Linker(InLinker)
			, System(InSystem)
		{
			PreAnimatedStorage = InLinker->PreAnimatedState.GetOrCreateStorage<FPreAnimatedAnimNextMixedSkeletalAnimationStorage>();
		}

		void ForEachEntity
		(
			FMovieSceneEntityID EntityID,
			FObjectComponent ObjectComponent,
			const TInstancedStruct<FMovieSceneMixedAnimationTarget>& Target,
			TSharedPtr<FAnimNextEvaluationTask> MixerTask
		) const
		{
			// Invalid or incompatible target, return.
			const FMovieSceneAnimNextInjectionTarget* InjectionTarget = Target.GetPtr<FMovieSceneAnimNextInjectionTarget>();
			if (!InjectionTarget)
			{
				return;
			}

			// TODO: It's valid (or will be) to use Anim Next without a Skeletal Mesh Component.
			// We'll need to refactor this to be able to pass an Anim Next component here and refactor core anim tracks to match.

			UAnimNextComponent* AnimNextComponent = nullptr;

			AnimNextComponent = Cast<UAnimNextComponent>(ObjectComponent.GetObject());

			if (!AnimNextComponent)
			{
				AActor* Actor = nullptr;
				// Could be a skeletal mesh component
				if (UActorComponent* ActorComponent = Cast<UActorComponent>(ObjectComponent.GetObject()))
				{
					Actor = ActorComponent->GetOwner();
				}
				else
				{
					Actor = Cast<AActor>(ObjectComponent.GetObject());
				}

				if (Actor)
				{
					AnimNextComponent = Actor->FindComponentByClass<UAnimNextComponent>();
				}
			}

			if (AnimNextComponent)
			{
				UE::AnimNext::FInjectionSite InjectionSite(InjectionTarget->InjectionSiteName);
				if (InjectionSite.DesiredSiteName == NAME_None)
				{
					InjectionSite.DesiredSiteName = GSequencerDefaultAnimNextInjectionSite;
					InjectionSite.bUseModuleFallback = true;
				}

				// If not currently injected, inject
				FMovieSceneAnimNextTargetData* TargetData = System->CurrentTargets.FindByPredicate([AnimNextComponent, InjectionSite](const FMovieSceneAnimNextTargetData& Data) { return Data.AnimNextComponent == AnimNextComponent && Data.InjectionSite.DesiredSiteName == InjectionSite.DesiredSiteName;});

				if (!TargetData)
				{
					TargetData = &System->CurrentTargets.AddDefaulted_GetRef();
					TargetData->AnimNextComponent = AnimNextComponent;
					TargetData->InjectionSite = InjectionSite;
					TargetData->Modifier = MakeShared<FMovieSceneAnimMixerEvaluationModifier>(MixerTask);

					// Inject
					TargetData->InjectionRequestHandle = UE::AnimNext::FInjectionUtils::InjectEvaluationModifier(AnimNextComponent, TargetData->Modifier.ToSharedRef(), TargetData->InjectionSite);

					// For now, we always restore state
					PreAnimatedStorage->BeginTrackingEntity(EntityID, true, FRootInstanceHandle(), AnimNextComponent);

					bool bAnimNextModuleEnabled = AnimNextComponent->IsEnabled();

					FCachePreAnimatedValueParams CacheParams;
					PreAnimatedStorage->CachePreAnimatedValue(
						CacheParams,
						AnimNextComponent,
						[InjectionHandle = TargetData->InjectionRequestHandle, AnimSystem=System, bAnimNextModuleEnabled](FObjectKey InKey) { return FPreAnimatedAnimNextState{InjectionHandle, AnimSystem, bAnimNextModuleEnabled }; });

					// Force enable the anim next module if not currently enabled
					if (!bAnimNextModuleEnabled)
					{
						AnimNextComponent->SetEnabled(true);
					}
				}
				else if(TargetData->Modifier.IsValid())
				{
					// Update Task
					TargetData->Modifier->TaskToInject = MixerTask;
				}
			}

		}
	};

} // namespace UE::MovieScene

void FMovieSceneAnimMixerEvaluationModifier::PostEvaluate(UE::AnimNext::FEvaluateTraversalContext& Context) const
{
	if (TaskToInject.IsValid())
	{
		Context.AppendTaskPtr(TaskToInject);
	}
}

UMovieSceneAnimNextTargetSystem::UMovieSceneAnimNextTargetSystem(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	using namespace UE::MovieScene;

	FMovieSceneTracksComponentTypes* TrackComponents = FMovieSceneTracksComponentTypes::Get();
	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	RelevantComponent = AnimMixerComponents->MixerTask;
	Phase = ESystemPhase::Scheduling;

	SystemCategories |= FSystemInterrogator::GetExcludedFromInterrogationCategory();

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		DefineImplicitPrerequisite(UMovieSceneAnimMixerSystem::StaticClass(), GetClass());
		DefineImplicitPrerequisite(GetClass(), UMovieSceneRestorePreAnimatedStateSystem::StaticClass());
	}
}

void UMovieSceneAnimNextTargetSystem::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UMovieSceneAnimNextTargetSystem* This = static_cast<UMovieSceneAnimNextTargetSystem*>(InThis);

	Super::AddReferencedObjects(InThis, Collector);

	for (const FMovieSceneAnimNextTargetData& TargetData : This->CurrentTargets)
	{
		if (TargetData.InjectionRequestHandle)
		{
			TargetData.InjectionRequestHandle->ExternalAddReferencedObjects(Collector);
		}
	}
}

void UMovieSceneAnimNextTargetSystem::OnUnlink()
{
	// Clean up system data
	for (const FMovieSceneAnimNextTargetData& TargetData : CurrentTargets)
	{
		// Remove injection
		if (TargetData.AnimNextComponent.Get() != nullptr && // This shouldn't be necessary due to UMovieSceneAnimNextTargetSystem::AddReferencedObjects, but somehow there is still a crash so we're going with the belt-and-braces approach
			TargetData.InjectionRequestHandle.IsValid())
		{
			UE::AnimNext::FInjectionUtils::Uninject(TargetData.InjectionRequestHandle);
		}
	}

	CurrentTargets.Empty();
}

void UMovieSceneAnimNextTargetSystem::OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler)
{
	using namespace UE::MovieScene;

	FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	FMovieSceneTracksComponentTypes* TrackComponents = FMovieSceneTracksComponentTypes::Get();
	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	// Evaluate anim tasks targeting an anim next injection point
	FTaskParams Params(TEXT("Apply AnimNext Animation Tasks"));
	Params.ForceGameThread();
	FTaskID EvaluateTask = FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(AnimMixerComponents->MeshComponent)
		.Read(AnimMixerComponents->Target)
		.Read(AnimMixerComponents->MixerTask)
		.SetParams(Params)
		.Schedule_PerEntity<FEvaluateAnimNextTasks>(&Linker->EntityManager, TaskScheduler,
			Linker, this);
}