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
#include "EntitySystem/MovieSceneEntitySystemRunner.h"
#include "Misc/ScopeRWLock.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneRootMotionSystem)

namespace UE::MovieScene
{
	struct FUpdateRootMotionData
	{
		void ForEachAllocation(
			const FEntityAllocation* Allocation,
			TRead<FObjectComponent> MeshComponents,
			TWrite<TSharedPtr<FMovieSceneMixerRootMotionComponentData>> RootMotions) const
		{
			using namespace UE::AnimNext;
			using namespace UE::MovieScene;

			for (int32 Index = 0; Index < Allocation->Num(); ++Index)
			{
				if (TSharedPtr<FMovieSceneMixerRootMotionComponentData> RootMotion = RootMotions[Index])
				{
					USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(MeshComponents[Index].GetObject());
					if (SkeletalMeshComponent && SkeletalMeshComponent != SkeletalMeshComponent->GetOwner()->GetRootComponent() && SkeletalMeshComponent != RootMotion->Target)
					{
						RootMotion->SetInverseMeshToActorRotation(SkeletalMeshComponent->GetOwner()->GetRootComponent()->GetComponentTransform().GetRelativeTransformReverse(SkeletalMeshComponent->GetComponentTransform()).GetRotation());
					}
				}
			}
		}
	};

	struct FSyncTransformTrackResult
	{
		UMovieSceneRootMotionSystem* System = nullptr;

		FMovieSceneTracksComponentTypes* TrackComponents = nullptr;
		
		FSyncTransformTrackResult(UMovieSceneRootMotionSystem* InRootMotionSystem)
		: System(InRootMotionSystem)
		{
			TrackComponents = FMovieSceneTracksComponentTypes::Get();
		}

		void ForEachAllocation(
			const FEntityAllocation* Allocation,
			TRead<FObjectKey> RootMotionTargets,
			TReadOneOrMoreOf<
			double, double, double,
			double, double, double,
			double, double, double>
			TransformBlendResults) const
		{
			using namespace UE::AnimNext;
			using namespace UE::MovieScene;

			const double* DoubleResults[9];
			{
				DoubleResults[0] = TransformBlendResults.Get<0>();
				DoubleResults[1] = TransformBlendResults.Get<1>();
				DoubleResults[2] = TransformBlendResults.Get<2>();
				DoubleResults[3] = TransformBlendResults.Get<3>();
				DoubleResults[4] = TransformBlendResults.Get<4>();
				DoubleResults[5] = TransformBlendResults.Get<5>();
				DoubleResults[6] = TransformBlendResults.Get<6>();
				DoubleResults[7] = TransformBlendResults.Get<7>();
				DoubleResults[8] = TransformBlendResults.Get<8>();
			}

			const bool bFullyAnimated =
				DoubleResults[0] && DoubleResults[1] && DoubleResults[2] &&
				DoubleResults[3] && DoubleResults[4] && DoubleResults[5] &&
				DoubleResults[6] && DoubleResults[7] && DoubleResults[8];


			TOptionalComponentReader<FIntermediate3DTransform> OptInitialValues =
				Allocation->TryReadComponents(TrackComponents->Parameters.Transform.InitialValue);

			for (int32 Index = 0; Index < Allocation->Num(); ++Index)
			{
				if (TSharedPtr<FMovieSceneMixerRootMotionComponentData>* RootMotionDataPtr = System->GetData().Find(RootMotionTargets[Index]))
				{
					// We have root motion for this object. Copy over the transform.
					if (RootMotionDataPtr->IsValid())
					{
						if (bFullyAnimated)
						{
							(*RootMotionDataPtr)->SetSequenceAnimationTransform(FTransform(
								FRotator(DoubleResults[4][Index], DoubleResults[5][Index], DoubleResults[3][Index]),
								FVector(DoubleResults[0][Index], DoubleResults[1][Index], DoubleResults[2][Index]),
								FVector(DoubleResults[6][Index], DoubleResults[7][Index], DoubleResults[8][Index])
							));
						}
						else
						{
							FRotator Rotation = FRotator::ZeroRotator;
							FVector Location = FVector::ZeroVector;
							FVector Scale = FVector::OneVector;

							if (OptInitialValues)
							{
								Rotation = OptInitialValues[Index].GetRotation();
								Location = OptInitialValues[Index].GetTranslation();
								Scale = OptInitialValues[Index].GetScale();
							}

							if (DoubleResults[0]) { Location.X = DoubleResults[0][Index]; }
							if (DoubleResults[1]) { Location.Y = DoubleResults[1][Index]; }
							if (DoubleResults[2]) { Location.Z = DoubleResults[2][Index]; }

							if (DoubleResults[3]) { Rotation.Roll = DoubleResults[3][Index]; }
							if (DoubleResults[4]) { Rotation.Pitch = DoubleResults[4][Index]; }
							if (DoubleResults[5]) { Rotation.Yaw = DoubleResults[5][Index]; }

							if (DoubleResults[6]) { Scale.X = DoubleResults[6][Index]; }
							if (DoubleResults[7]) { Scale.Y = DoubleResults[7][Index]; }
							if (DoubleResults[8]) { Scale.Z = DoubleResults[8][Index]; }

							(*RootMotionDataPtr)->SetSequenceAnimationTransform(FTransform(Rotation, Location, Scale));
						}
					}
				}
			}
		}
	};
};


TOptional<FTransform> FMovieSceneMixerRootMotionComponentData::GetSequenceAnimationTransform() const
{
	UE::TReadScopeLock ScopeLock(RootMotionLock);
	return SequenceAnimationTransform;
}

void FMovieSceneMixerRootMotionComponentData::SetSequenceAnimationTransform(const FTransform& InTransform)
{
	UE::TWriteScopeLock ScopeLock(RootMotionLock);
	SequenceAnimationTransform = InTransform;
}

TOptional<FQuat> FMovieSceneMixerRootMotionComponentData::GetInverseMeshToActorRotation() const
{
	UE::TReadScopeLock ScopeLock(RootMotionLock);
	return InverseMeshToActorRotation;
}

void FMovieSceneMixerRootMotionComponentData::SetInverseMeshToActorRotation(const FQuat& InInverseMeshToActorRotation)
{
	UE::TWriteScopeLock ScopeLock(RootMotionLock);
	InverseMeshToActorRotation = InInverseMeshToActorRotation;
}

TOptional<FTransform> FMovieSceneMixerRootMotionComponentData::GetRootTransform() const
{
	UE::TReadScopeLock ScopeLock(RootMotionLock);
	return RootTransform;
}

bool FMovieSceneMixerRootMotionComponentData::ConsumeRootTransform(FTransform& OutTransform)
{
	UE::TWriteScopeLock ScopeLock(RootMotionLock);
	if (RootTransform.IsSet())
	{
		OutTransform = RootTransform.GetValue();
		RootTransform.Reset();
		return true;
	}
	return false;
}


void FMovieSceneMixerRootMotionComponentData::SetRootTransform(const FTransform& InTransform)
{
	UE::TWriteScopeLock ScopeLock(RootMotionLock);
	RootTransform = InTransform;
}


void FMovieSceneMixerRootMotionComponentData::Reset()
{
	UE::TWriteScopeLock ScopeLock(RootMotionLock);
	SequenceAnimationTransform.Reset();
	InverseMeshToActorRotation.Reset();
	RootTransform.Reset();
}

FAnimNextConvertRootMotionToWorldSpaceTask::FAnimNextConvertRootMotionToWorldSpaceTask(const TSharedPtr<FMovieSceneMixerRootMotionComponentData>& InRootMotionData)
	: RootMotionData(InRootMotionData)
{
}

FAnimNextConvertRootMotionToWorldSpaceTask FAnimNextConvertRootMotionToWorldSpaceTask::Make(const TSharedPtr<FMovieSceneMixerRootMotionComponentData>& InRootMotionData)
{
	return FAnimNextConvertRootMotionToWorldSpaceTask(InRootMotionData);
}

void FAnimNextConvertRootMotionToWorldSpaceTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	using namespace UE::AnimNext; 
	using namespace UE::MovieScene;

	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();
	TOptional<FTransform> SequenceAnimationTransform = RootMotionData.IsValid() ? RootMotionData->GetSequenceAnimationTransform() : TOptional<FTransform>();
	if (SequenceAnimationTransform.IsSet() && EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Attributes | EEvaluationFlags::Trajectory))
	{
		if (TUniquePtr<FKeyframeState>* Keyframe = VM.PeekValueMutable<TUniquePtr<FKeyframeState>>(KEYFRAME_STACK_NAME, 0))
		{
			if (Keyframe->IsValid())
			{
				if (FTransformAnimationAttribute* RootMotionAttribute = (*Keyframe)->Attributes.Find<FTransformAnimationAttribute>(AnimMixerComponents->RootTransformAttributeId))
				{
					FTransform RelativeTransform = RootMotionAttribute->Value;
					TOptional<FQuat> InverseMeshToActorRotation = RootMotionData->GetInverseMeshToActorRotation();
					if (InverseMeshToActorRotation.IsSet())
					{
						RelativeTransform.SetTranslation(InverseMeshToActorRotation.GetValue() * RelativeTransform.GetTranslation());
					}
					RelativeTransform = RelativeTransform * SequenceAnimationTransform.GetValue();
					RootMotionAttribute->Value = RelativeTransform;
				}
			}
		}
	}
}

FAnimNextStoreRootTransformTask::FAnimNextStoreRootTransformTask(const TSharedPtr<FMovieSceneMixerRootMotionComponentData>& InRootMotionData)
	: RootMotionData(InRootMotionData)
{

}

FAnimNextStoreRootTransformTask FAnimNextStoreRootTransformTask::Make(const TSharedPtr<FMovieSceneMixerRootMotionComponentData>& InRootMotionData)
{
	return FAnimNextStoreRootTransformTask(InRootMotionData);
}


void FAnimNextStoreRootTransformTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	using namespace UE::AnimNext;
	using namespace UE::MovieScene;

	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	if (RootMotionData.IsValid() && EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Attributes | EEvaluationFlags::Trajectory))
	{
		if (TUniquePtr<FKeyframeState>* Keyframe = VM.PeekValueMutable<TUniquePtr<FKeyframeState>>(KEYFRAME_STACK_NAME, 0))
		{
			if (Keyframe->IsValid())
			{
				if (FTransformAnimationAttribute* RootMotionAttribute = (*Keyframe)->Attributes.Find<FTransformAnimationAttribute>(AnimMixerComponents->RootTransformAttributeId))
				{
					RootMotionData->SetRootTransform(RootMotionAttribute->Value);
				}
			}
		}
	}
}

UMovieSceneRootMotionSystem::UMovieSceneRootMotionSystem(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	using namespace UE::MovieScene;

	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	RelevantComponent = AnimMixerComponents->MixerRootMotion;
	Phase = ESystemPhase::Instantiation | ESystemPhase::Scheduling;

	SystemCategories |= FSystemInterrogator::GetExcludedFromInterrogationCategory();

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		DefineImplicitPrerequisite(UMovieScenePiecewiseDoubleBlenderSystem::StaticClass(), GetClass());
		DefineImplicitPrerequisite(UMovieSceneAnimMixerSystem::StaticClass(), GetClass()); 
	}
}

#if WITH_EDITOR
void UMovieSceneRootMotionSystem::OnLink()
{
	if (OnBeginActorMovementHandle.IsValid() == false)
	{
		OnBeginActorMovementHandle = GEditor->OnBeginObjectMovement().Add(UEditorEngine::FOnBeginTransformObject::FDelegate::CreateLambda([this](UObject&)
			{
				bActorBeingMoved = true;
			}));
	}

	if (OnEndActorMovementHandle.IsValid() == false)
	{
		OnEndActorMovementHandle = GEditor->OnEndObjectMovement().Add(UEditorEngine::FOnEndTransformObject::FDelegate::CreateLambda([this](UObject&)
			{
				bActorBeingMoved = false;
			}));
	}
}

void UMovieSceneRootMotionSystem::OnUnlink()
{
	GEditor->OnBeginObjectMovement().Remove(OnBeginActorMovementHandle);
	OnBeginActorMovementHandle.Reset();
	GEditor->OnEndObjectMovement().Remove(OnEndActorMovementHandle);
	OnEndActorMovementHandle.Reset();
}

#endif

void UMovieSceneRootMotionSystem::FinishDestroy()
{
	Super::FinishDestroy();
}


void UMovieSceneRootMotionSystem::OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents)
{
	using namespace UE::MovieScene;

	FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	FMovieSceneTracksComponentTypes* TrackComponents = FMovieSceneTracksComponentTypes::Get();
	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();
	TSharedRef<FMovieSceneEntitySystemRunner> Runner = Linker->GetRunner();

	if (Runner->GetCurrentPhase() == ESystemPhase::Instantiation)
	{
		TArray<FMovieSceneEntityID> StaleRootMotion;
		// Remove stale root motion from expiring mixers
		FEntityTaskBuilder()
			.ReadEntityIDs()
			.FilterAll({ AnimMixerComponents->MixerTask, BuiltInComponents->Tags.NeedsUnlink })
			.Iterate_PerEntity(&Linker->EntityManager, [&StaleRootMotion](FMovieSceneEntityID EntityID)
				{
					StaleRootMotion.Add(EntityID);
				});

		// Remove stale root motion from mixers without root motion components that need linking
		FEntityTaskBuilder()
			.ReadEntityIDs()
			.FilterNone({ AnimMixerComponents->MixerRootMotion })
			.FilterAll({ BuiltInComponents->Tags.NeedsLink, AnimMixerComponents->MixerTask})
			.Iterate_PerEntity(&Linker->EntityManager, [&StaleRootMotion](FMovieSceneEntityID EntityID)
				{
					StaleRootMotion.Add(EntityID);
				});

		if (!StaleRootMotion.IsEmpty())
		{
			for (auto It = RootMotionData.CreateIterator(); It; ++It)
			{
				if (It->Value.IsValid() && StaleRootMotion.Contains(It->Value->MixerEntityID))
				{
					It.RemoveCurrent();
				}
			}
		}

		// Track or update root motion
		FEntityTaskBuilder()
		.ReadEntityIDs()
		.Read(AnimMixerComponents->MixerRootMotion)
		.FilterAll({BuiltInComponents->Tags.NeedsLink })
		.Iterate_PerEntity(&Linker->EntityManager, [this](FMovieSceneEntityID EntityID, TSharedPtr<FMovieSceneMixerRootMotionComponentData> InRootMotion)
			{
				// Clear any existing data on that entity
				for (auto It = RootMotionData.CreateIterator(); It; ++It)
				{
					if (It->Value.IsValid() && It->Value->MixerEntityID == EntityID)
					{
						It.RemoveCurrent();
					}
				}

				if (InRootMotion.IsValid() && InRootMotion->Target.IsValid())
				{
					RootMotionData.Add(InRootMotion->Target.Get(), InRootMotion);
				}
			});
	}
}

void UMovieSceneRootMotionSystem::OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler)
{
	using namespace UE::MovieScene;

	FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	FMovieSceneTracksComponentTypes* TrackComponents = FMovieSceneTracksComponentTypes::Get();
	FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	// Zero out all transforms to start
	for (TTuple<FObjectKey, TSharedPtr<FMovieSceneMixerRootMotionComponentData>>& RootMotion : RootMotionData)
	{
		RootMotion.Value->Reset();
	}

	// Update some optional root motion data used later in the frame for calculation
	FEntityTaskBuilder()
		.Read(AnimMixerComponents->MeshComponent)
		.Write(AnimMixerComponents->MixerRootMotion)
		.SetDesiredThread(Linker->EntityManager.GetGatherThread())
		.Schedule_PerAllocation<FUpdateRootMotionData>(&Linker->EntityManager, TaskScheduler);

	// Copy the component transform blend result to the root motion component data
	FEntityTaskBuilder()
	.Read(BuiltInComponents->BoundObjectKey)
	.ReadOneOrMoreOf(BuiltInComponents->DoubleResult[0],
					BuiltInComponents->DoubleResult[1],
					BuiltInComponents->DoubleResult[2],
					BuiltInComponents->DoubleResult[3],
					BuiltInComponents->DoubleResult[4],
					BuiltInComponents->DoubleResult[5],
					BuiltInComponents->DoubleResult[6],
					BuiltInComponents->DoubleResult[7],
					BuiltInComponents->DoubleResult[8])
	.FilterAll({TrackComponents->ComponentTransform.PropertyTag})
	.FilterNone({BuiltInComponents->BlendChannelInput})
	.SetDesiredThread(Linker->EntityManager.GetGatherThread())
	.Schedule_PerAllocation<FSyncTransformTrackResult>(&Linker->EntityManager, TaskScheduler, this);
}

void UMovieSceneRootMotionSystem::ApplyRootMotion()
{
#if WITH_EDITOR
	if (bActorBeingMoved)
	{
		return;
	}
#endif

	for (TTuple<FObjectKey, TSharedPtr<FMovieSceneMixerRootMotionComponentData>> RootMotionTuple : RootMotionData)
	{
		if (TSharedPtr<FMovieSceneMixerRootMotionComponentData> RootMotion = RootMotionTuple.Value)
		{
			if (RootMotion->Target.IsValid())
			{
				FTransform RelativeTransform;
				if (RootMotion->ConsumeRootTransform(RelativeTransform))
				{
					RootMotion->Target->SetRelativeLocationAndRotation(RelativeTransform.GetLocation(), RelativeTransform.GetRotation().Rotator());
				}
			}
		}
	}
}
