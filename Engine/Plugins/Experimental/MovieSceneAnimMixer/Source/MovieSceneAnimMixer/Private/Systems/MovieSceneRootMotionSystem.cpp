// Copyright Epic Games, Inc. All Rights Reserved.

#include "Systems/MovieSceneRootMotionSystem.h"

#include "EntitySystem/BuiltInComponentTypes.h"
#include "EntitySystem/IMovieSceneTaskScheduler.h"
#include "MovieSceneTracksComponentTypes.h"

#include "EvaluationVM/EvaluationTask.h"
#include "EvaluationVM/EvaluationVM.h"

#include "Systems/MovieSceneAnimMixerSystem.h"
#include "AnimMixerComponentTypes.h"

#include "Components/SkeletalMeshComponent.h"
#include "Graph/AnimNext_LODPose.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "EntitySystem/Interrogation/MovieSceneInterrogationLinker.h"
#include "Systems/MovieScenePiecewiseDoubleBlenderSystem.h"
#include "Misc/MemStack.h"
#include "EntitySystem/MovieSceneEntitySystemTask.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "Systems/MovieScenePropertyInstantiator.h"
#include "EntitySystem/Interrogation/MovieSceneInterrogatedPropertyInstantiator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneRootMotionSystem)

namespace UE::MovieScene
{
	struct FEvaluateRootMotion
	{
		void ForEachEntity
		(
			FObjectComponent MeshComponent,
			TSharedPtr<FAnimNextEvaluationTask> MixerTask,
			ESwapRootBone RootMotionType,
			double& DoubleResult0,
			double& DoubleResult1,
			double& DoubleResult2,
			double& DoubleResult3,
			double& DoubleResult4,
			double& DoubleResult5,
			double& DoubleResult6,
			double& DoubleResult7,
			double& DoubleResult8
		) const
		{
			using namespace UE::AnimNext;
			using namespace UE::MovieScene;

			// Zero out the root motion to start
			DoubleResult0 = 0;
			DoubleResult1 = 0;
			DoubleResult2 = 0;
			DoubleResult3 = 0;
			DoubleResult4 = 0;
			DoubleResult5 = 0;
			DoubleResult6 = 0;
			DoubleResult7 = 0;
			DoubleResult8 = 0;

			if (RootMotionType == ESwapRootBone::SwapRootBone_None)
			{
				
				return;
			}

			FAnimMixerComponentTypes* AnimMixerTypes = FAnimMixerComponentTypes::Get();

			USkeletalMeshComponent* SkeletalMeshComponent = CastChecked<USkeletalMeshComponent>(MeshComponent.GetObject());
			ensureMsgf(SkeletalMeshComponent, TEXT("Attempting to apply animation to an anim instance without a valid skeletal mesh component."));

			if (!SkeletalMeshComponent || !SkeletalMeshComponent->GetSkeletalMeshAsset())
			{
				return;
			}

			if (MixerTask.IsValid())
			{
				FMemMark Mark(FMemStack::Get());
				FDataHandle RefPoseHandle = FDataRegistry::Get()->GetOrGenerateReferencePose(SkeletalMeshComponent);
				FAnimNextGraphReferencePose GraphReferencePose(RefPoseHandle);

				const FReferencePose& RefPose = RefPoseHandle.GetRef<FReferencePose>();
				TOptional<FTransform> ResultTransform;
				{
					// Mix just the root motion
					FEvaluationVM EvaluationVM(EEvaluationFlags::Trajectory, RefPose, 0);

					MixerTask->Execute(EvaluationVM);

					TUniquePtr<FKeyframeState> EvaluatedKeyframe;
					if (EvaluationVM.PopValue(KEYFRAME_STACK_NAME, EvaluatedKeyframe))
					{
						if (EvaluatedKeyframe.IsValid())
						{
							if (FTransformAnimationAttribute* RootMotionAttribute = EvaluatedKeyframe->Attributes.Find<FTransformAnimationAttribute>(AnimMixerTypes->RootTransformAttributeId))
							{
								ResultTransform = RootMotionAttribute->Value;
							}
						}
					}
				}

				if (ResultTransform.IsSet())
				{
					if (RootMotionType == ESwapRootBone::SwapRootBone_Actor)
					{
						AActor* Actor = SkeletalMeshComponent->GetOwner();
						if (Actor && Actor->GetRootComponent())
						{
							// Compensate for any mesh component rotation
							FQuat InverseMeshToActorRotation = SkeletalMeshComponent->GetOwner()->GetRootComponent()->GetComponentTransform().GetRelativeTransformReverse(SkeletalMeshComponent->GetComponentTransform()).GetRotation();
							ResultTransform->SetTranslation(InverseMeshToActorRotation * ResultTransform->GetTranslation());
						}
					}

					DoubleResult0 = ResultTransform->GetTranslation().X;
					DoubleResult1 = ResultTransform->GetTranslation().Y;
					DoubleResult2 = ResultTransform->GetTranslation().Z;

					FVector Euler = ResultTransform->Rotator().Euler();
					DoubleResult3 = Euler.X;
					DoubleResult4 = Euler.Y;
					DoubleResult5 = Euler.Z;

					// For now ignore scale. There's probably a better way to do this.
					DoubleResult6 = 0; //ResultTransform->GetScale3D().X;
					DoubleResult7 = 0; //ResultTransform->GetScale3D().Y;
					DoubleResult8 = 0; //ResultTransform->GetScale3D().Z;*/
				}
			}
		}
	};
};

UMovieSceneRootMotionSystem::UMovieSceneRootMotionSystem(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	using namespace UE::MovieScene;

	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	RelevantComponent = AnimMixerComponents->MixerTask;
	Phase = ESystemPhase::Scheduling;

	SystemCategories |= FSystemInterrogator::GetExcludedFromInterrogationCategory();

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		DefineImplicitPrerequisite(GetClass(), UMovieScenePiecewiseDoubleBlenderSystem::StaticClass());
		DefineImplicitPrerequisite(UMovieSceneAnimMixerSystem::StaticClass(), GetClass()); 
	}
}

void UMovieSceneRootMotionSystem::OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler)
{
	using namespace UE::MovieScene;

	FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	// Evaluate root motion
	FTaskID EvaluateTask = FEntityTaskBuilder()
		.Read(AnimMixerComponents->MeshComponent)
		.Read(AnimMixerComponents->MixerTask)
		.Read(AnimMixerComponents->RootMotionType)
		.Write(BuiltInComponents->DoubleResult[0])
		.Write(BuiltInComponents->DoubleResult[1])
		.Write(BuiltInComponents->DoubleResult[2])
		.Write(BuiltInComponents->DoubleResult[3])
		.Write(BuiltInComponents->DoubleResult[4])
		.Write(BuiltInComponents->DoubleResult[5])
		.Write(BuiltInComponents->DoubleResult[6])
		.Write(BuiltInComponents->DoubleResult[7])
		.Write(BuiltInComponents->DoubleResult[8])
		.SetDesiredThread(Linker->EntityManager.GetGatherThread())
		.Schedule_PerEntity<FEvaluateRootMotion>(&Linker->EntityManager, TaskScheduler);
}