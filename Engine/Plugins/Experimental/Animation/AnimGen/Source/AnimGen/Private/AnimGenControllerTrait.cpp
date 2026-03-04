// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenControllerTrait.h"

#include "AnimDatabaseMath.h"
#include "AnimGenBehavior.h"
#include "AnimGenAutoEncoder.h"
#include "AnimGenLog.h"
#include "AnimGenTasks.h"
#include "EvaluationVM/Tasks/PushReferenceKeyframe.h"
#include "LearningNeuralNetwork.h"
#include "LearningRandom.h"
#include "DrawDebugLibrary.h"
#include "IPoseHistory.h"
#include "PoseSearch/PoseSearchHistory.h"
#include "Animation/AnimTypes.h"
#include "Engine/SkeletalMesh.h"

#include "AnimationRuntime.h"
#include "TraitCore/ExecutionContext.h"

namespace UE::UAF
{
	AUTO_REGISTER_ANIM_TRAIT(FAnimGenControllerTrait)

	// Trait implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IEvaluate) \
		GeneratorMacro(IUpdate) \
		GeneratorMacro(INotifySource) \
		GeneratorMacro(IGarbageCollection) \

	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FAnimGenControllerTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FAnimGenControllerTrait::OnBecomeRelevant(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::OnBecomeRelevant(Context, Binding, TraitState);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		check(InstanceData);

		InstanceData->bPoseStateRequiresReset = true;
	}

	void FAnimGenControllerTrait::PostUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::PostUpdate(Context, Binding, TraitState);

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const float DeltaTime = TraitState.GetDeltaTime();

		// Update Controller

		UAnimGenController* InputController = SharedData->GetController(Binding);
		if (!InputController || !InputController->IsValid()) { InstanceData->ActiveController = nullptr; return; }

		// Controller has changed so reset internal state

		if (InputController != InstanceData->ActiveController || !InstanceData->PoseState.IsValid())
		{
			// Update Active Controller

			InstanceData->ActiveController = InputController;

			// Get Control Schema

			const FAnimGenControlSchema& ControlSchema = InstanceData->ActiveController->ControlSchema;
			const FAnimGenControlSchemaElement& ControlSchemaElement = InstanceData->ActiveController->ControlSchemaElement;
			check(ControlSchema.ObservationSchema.IsValid() && ControlSchema.ObservationSchema->Schema.IsValid(ControlSchemaElement.SchemaElement));

			InstanceData->ControlVectorSize = ControlSchema.ObservationSchema->Schema.GetObservationVectorSize(ControlSchemaElement.SchemaElement);
			InstanceData->EncodedControlVectorSize = ControlSchema.ObservationSchema->Schema.GetEncodedVectorSize(ControlSchemaElement.SchemaElement);
			InstanceData->ControlDistributionVectorSize = ControlSchema.ObservationSchema->Schema.GetObservationDistributionVectorSize(ControlSchemaElement.SchemaElement);

			InstanceData->ControlVector.SetNumUninitialized({ 1, InstanceData->ControlVectorSize });
			InstanceData->EncodedControlVector.SetNumUninitialized({ 1, InstanceData->EncodedControlVectorSize });
			UE::Learning::Array::Zero(InstanceData->ControlVector);
			UE::Learning::Array::Zero(InstanceData->EncodedControlVector);

			// Get Networks

			check(InstanceData->ActiveController->ControlEncoderNetwork);
			check(InstanceData->ActiveController->LOD0Network);
			check(InstanceData->ActiveController->LOD1Network);
			check(InstanceData->ActiveController->LOD2Network);

			InstanceData->ControlEncoderInference = InstanceData->ActiveController->ControlEncoderNetwork->GetNetwork()->CreateInferenceObject(1);
			InstanceData->LOD0Inference = InstanceData->ActiveController->LOD0Network->GetNetwork()->CreateInferenceObject(1);
			InstanceData->LOD1Inference = InstanceData->ActiveController->LOD1Network->GetNetwork()->CreateInferenceObject(1);
			InstanceData->LOD2Inference = InstanceData->ActiveController->LOD2Network->GetNetwork()->CreateInferenceObject(1);

			UAnimGenAutoEncoder* AutoEncoder = InstanceData->ActiveController->AutoEncoder;
			check(AutoEncoder);
			check(AutoEncoder->EncoderNetwork);
			check(AutoEncoder->DecoderNetwork);

			InstanceData->EncoderInference = AutoEncoder->EncoderNetwork->GetNetwork()->CreateInferenceObject(1);
			InstanceData->DecoderInference = AutoEncoder->DecoderNetwork->GetNetwork()->CreateInferenceObject(1);

			// Reset Pose State

			const int32 BoneNum = AutoEncoder->GetBoneNum();

			InstanceData->PoseState = UAnimDatabasePoseStateLibrary::MakePoseState();

			InstanceData->PoseState.PrevPoseData->RootData.Resize(1);
			InstanceData->PoseState.PrevPoseData->LocalBoneData.Resize(1, BoneNum);
			InstanceData->PoseState.PrevPoseData->AttributeData.Resize(1, AutoEncoder->GetAttributeTypes());
			AutoEncoder->SetDefaultPoseData(InstanceData->PoseState.PrevPoseData->View());

			InstanceData->PoseState.CurrPoseData->RootData.Resize(1);
			InstanceData->PoseState.CurrPoseData->LocalBoneData.Resize(1, BoneNum);
			InstanceData->PoseState.CurrPoseData->AttributeData.Resize(1, AutoEncoder->GetAttributeTypes());
			AutoEncoder->SetDefaultPoseData(InstanceData->PoseState.CurrPoseData->View());

			InstanceData->PoseState.PoseGlobalBoneData->Resize(1, BoneNum);

			InstanceData->OutputPoseData.Resize(1, BoneNum, AutoEncoder->GetAttributeTypes());
			AutoEncoder->SetDefaultPoseData(InstanceData->OutputPoseData.View());

			// Compute Pose Vector

			InstanceData->EncodedPoseVectorSize = AutoEncoder->GetEncodingSize();
			InstanceData->PoseVectorSize = AutoEncoder->GetPoseVectorSize();

			InstanceData->EncodedPoseVector.SetNumUninitialized({ 1, InstanceData->EncodedPoseVectorSize });
			InstanceData->NextEncodedPoseVector.SetNumUninitialized({ 1, InstanceData->EncodedPoseVectorSize });
			InstanceData->UnnormalizedEncodedPoseVector.SetNumUninitialized({ 1, InstanceData->EncodedPoseVectorSize });
			InstanceData->PoseVector.SetNumUninitialized({ 1, InstanceData->PoseVectorSize });
			InstanceData->DenoiserInputVector.SetNumUninitialized({ 1, InstanceData->EncodedPoseVectorSize * 2 + 1 + InstanceData->EncodedControlVectorSize });
			UE::Learning::Array::Zero(InstanceData->EncodedPoseVector);
			UE::Learning::Array::Zero(InstanceData->NextEncodedPoseVector);
			UE::Learning::Array::Zero(InstanceData->UnnormalizedEncodedPoseVector);
			UE::Learning::Array::Zero(InstanceData->PoseVector);
			UE::Learning::Array::Zero(InstanceData->DenoiserInputVector);

			// Pose Needs Reset

			InstanceData->bPoseStateRequiresReset = true;
		}

		// Check Controls are Valid

		const FAnimGenControlSchema& ControlSchema = InstanceData->ActiveController->ControlSchema;
		const FAnimGenControlSchemaElement& ControlSchemaElement = InstanceData->ActiveController->ControlSchemaElement;
		check(ControlSchema.ObservationSchema.IsValid() && ControlSchema.ObservationSchema->Schema.IsValid(ControlSchemaElement.SchemaElement));

		const FAnimGenControlObject& ControlObject = SharedData->GetControlObject(Binding);
		const FAnimGenControlObjectElement& ControlObjectElement = SharedData->GetControlObjectElement(Binding);

		if (!UAnimGenControls::ValidateControlObjectMatchesSchema(ControlSchema, ControlSchemaElement, ControlObject, ControlObjectElement))
		{
			if (ControlObject.IsValid())
			{
				FWriteScopeLock ObjectLock(ControlObject.ObservationObject->Lock);
				ControlObject.ObservationObject->Object.Reset();
			}

			InstanceData->bPoseStateRequiresReset = true;
			InstanceData->bControlsValid = false;
			return;
		}

		InstanceData->bControlsValid = true;

		// Set Control Vector

		{
			FReadScopeLock ObjectLock(ControlObject.ObservationObject->Lock);

			UE::Learning::Observation::SetVectorFromObject(
				InstanceData->ControlVector[0],
				ControlSchema.ObservationSchema->Schema,
				ControlSchemaElement.SchemaElement,
				ControlObject.ObservationObject->Object,
				ControlObjectElement.ObjectElement);
		}

		// Reset Control Object

		{
			FWriteScopeLock ObjectLock(ControlObject.ObservationObject->Lock);
			ControlObject.ObservationObject->Object.Reset();
		}

		// Clamp Control Vectors

		UAnimGenController* Controller = InstanceData->ActiveController;
		check(Controller);

		UE::Learning::Observation::ClampToObservationDistributionMinMax(
			InstanceData->ControlVector[0],
			Controller->ControlVectorDistributionMins,
			Controller->ControlVectorDistributionMaxs,
			ControlSchema.ObservationSchema->Schema,
			ControlSchemaElement.SchemaElement);

		// Get Controller Data

		check(InstanceData->ActiveController->IsValid());
		check(InstanceData->PoseState.IsValid());

		UAnimGenAutoEncoder* AutoEncoder = InstanceData->ActiveController->AutoEncoder;

		check(AutoEncoder);
		check(InstanceData->PoseState.IsValid());

		const UE::PoseSearch::IPoseHistory* PoseHistory = nullptr;

		TTraitBinding<UE::UAF::IPoseHistory> PoseHistoryTrait;
		if (Context.GetScopedInterface<UE::UAF::IPoseHistory>(PoseHistoryTrait))
		{
			PoseHistory = PoseHistoryTrait.GetPoseHistory(Context);
		}

		// Reset Pose

		if (InstanceData->bPoseStateRequiresReset)
		{
			// Set to default

			AutoEncoder->SetDefaultPoseData(InstanceData->PoseState.PrevPoseData->View());
			AutoEncoder->SetDefaultPoseData(InstanceData->PoseState.CurrPoseData->View());

			// Reset Using Pose History

			if (PoseHistory)
			{
				USkeleton* Skeleton = 
					Context.GetBindingObject().Get() && 
					Context.GetBindingObject()->GetSkeletalMeshAsset() ?
					Context.GetBindingObject()->GetSkeletalMeshAsset()->GetSkeleton() : nullptr;

				// Reset Root

				FTransform CurrRootTransform = FTransform::Identity;

				// TODO: Get Skeleton
				if (PoseHistory->GetTransformAtTime(0.0f, CurrRootTransform, Skeleton, 0, UE::PoseSearch::WorldSpaceIndexType))
				{
					InstanceData->PoseState.CurrPoseData->RootData.RootLocations[0] = CurrRootTransform.GetLocation();
					InstanceData->PoseState.CurrPoseData->RootData.RootRotations[0] = ((FQuat4f)CurrRootTransform.GetRotation()).GetNormalized();
					InstanceData->PoseState.CurrPoseData->RootData.RootScales[0] = (FVector3f)CurrRootTransform.GetScale3D();

					FTransform PrevRootTransform = FTransform::Identity;

					if (DeltaTime > UE_SMALL_NUMBER &&
						PoseHistory->GetTransformAtTime(-DeltaTime, PrevRootTransform, Skeleton, 0, UE::PoseSearch::WorldSpaceIndexType))
					{
						const FVector3f RootLinearVelocity = (FVector3f)(CurrRootTransform.GetLocation() - PrevRootTransform.GetLocation()) / DeltaTime;
						const FVector3f RootAngularVelocity = (FVector3f)(CurrRootTransform.GetRotation() * PrevRootTransform.GetRotation().Inverse()).GetShortestArcWith(FQuat::Identity).ToRotationVector() / DeltaTime;
						const FVector3f RootScalarVelocity = UE::AnimDatabase::Math::VectorLogSafe(UE::AnimDatabase::Math::VectorDivMax((FVector3f)CurrRootTransform.GetScale3D(), (FVector3f)PrevRootTransform.GetScale3D())) / DeltaTime;

						InstanceData->PoseState.PrevPoseData->RootData.RootLocations[0] = PrevRootTransform.GetLocation();
						InstanceData->PoseState.PrevPoseData->RootData.RootRotations[0] = ((FQuat4f)PrevRootTransform.GetRotation()).GetNormalized();
						InstanceData->PoseState.PrevPoseData->RootData.RootScales[0] = (FVector3f)PrevRootTransform.GetScale3D();

						InstanceData->PoseState.CurrPoseData->RootData.RootLinearVelocities[0] = RootLinearVelocity;
						InstanceData->PoseState.CurrPoseData->RootData.RootAngularVelocities[0] = RootAngularVelocity;
						InstanceData->PoseState.CurrPoseData->RootData.RootScalarVelocities[0] = RootScalarVelocity;

						InstanceData->PoseState.PrevPoseData->RootData.RootLinearVelocities[0] = RootLinearVelocity;
						InstanceData->PoseState.PrevPoseData->RootData.RootAngularVelocities[0] = RootAngularVelocity;
						InstanceData->PoseState.PrevPoseData->RootData.RootScalarVelocities[0] = RootScalarVelocity;
					}
					else
					{
						InstanceData->PoseState.PrevPoseData->RootData.RootLocations[0] = CurrRootTransform.GetLocation();
						InstanceData->PoseState.PrevPoseData->RootData.RootRotations[0] = ((FQuat4f)CurrRootTransform.GetRotation()).GetNormalized();
						InstanceData->PoseState.PrevPoseData->RootData.RootScales[0] = (FVector3f)CurrRootTransform.GetScale3D();
					}
				}
				else
				{
					const FTransform ComponentRootTransform = SharedData->GetMeshTransform(Binding);

					InstanceData->PoseState.CurrPoseData->RootData.RootLocations[0] = ComponentRootTransform.GetLocation();
					InstanceData->PoseState.CurrPoseData->RootData.RootRotations[0] = ((FQuat4f)ComponentRootTransform.GetRotation()).GetNormalized();
					InstanceData->PoseState.CurrPoseData->RootData.RootScales[0] = (FVector3f)ComponentRootTransform.GetScale3D();

					InstanceData->PoseState.PrevPoseData->RootData.RootLocations[0] = ComponentRootTransform.GetLocation();
					InstanceData->PoseState.PrevPoseData->RootData.RootRotations[0] = ((FQuat4f)ComponentRootTransform.GetRotation()).GetNormalized();
					InstanceData->PoseState.PrevPoseData->RootData.RootScales[0] = (FVector3f)ComponentRootTransform.GetScale3D();
				}

				// Reset Bones

				const int32 BoneNum = AutoEncoder->GetBoneNum();

				// We iterate from 1 to ignore "root" bone since that will be adjusted by root offset bone
				for (int32 BoneIdx = 1; BoneIdx < BoneNum; BoneIdx++)
				{
					const int32 ParentIdx = AutoEncoder->GetBoneParents()[BoneIdx];
					if (ParentIdx == INDEX_NONE) { continue; }

					if (!Skeleton) { continue; }
					const int32 SkeletonBoneIdx = Skeleton->GetReferenceSkeleton().FindBoneIndex(InstanceData->ActiveController->AutoEncoder->GetBoneName(BoneIdx));
					const int32 SkeletonParentIdx = Skeleton->GetReferenceSkeleton().FindBoneIndex(InstanceData->ActiveController->AutoEncoder->GetBoneName(ParentIdx));
					if (SkeletonBoneIdx == INDEX_NONE || SkeletonParentIdx == INDEX_NONE) { continue; }

					FTransform CurrBoneTransform = FTransform::Identity;
					FTransform CurrParentTransform = FTransform::Identity;

					if (PoseHistory->GetTransformAtTime(0.0f, CurrBoneTransform, Skeleton, SkeletonBoneIdx) &&
						PoseHistory->GetTransformAtTime(0.0f, CurrParentTransform, Skeleton, SkeletonParentIdx))
					{
						FTransform CurrTransform = CurrBoneTransform * CurrParentTransform.Inverse();

						InstanceData->PoseState.CurrPoseData->LocalBoneData.BoneLocations[0][BoneIdx] = (FVector3f)CurrTransform.GetLocation();
						InstanceData->PoseState.CurrPoseData->LocalBoneData.BoneRotations[0][BoneIdx] = (FQuat4f)CurrTransform.GetRotation();
						InstanceData->PoseState.CurrPoseData->LocalBoneData.BoneScales[0][BoneIdx] = (FVector3f)CurrTransform.GetScale3D();

						FTransform PrevBoneTransform = FTransform::Identity;
						FTransform PrevParentTransform = FTransform::Identity;

						if (DeltaTime > UE_SMALL_NUMBER &&
							PoseHistory->GetTransformAtTime(-DeltaTime, PrevBoneTransform, Skeleton, SkeletonBoneIdx) &&
							PoseHistory->GetTransformAtTime(-DeltaTime, PrevParentTransform, Skeleton, SkeletonParentIdx))
						{
							FTransform PrevTransform = PrevBoneTransform * PrevParentTransform.Inverse();

							const FVector3f LinearVelocity = (FVector3f)(CurrTransform.GetLocation() - PrevTransform.GetLocation()) / DeltaTime;
							const FVector3f AngularVelocity = (FVector3f)(CurrTransform.GetRotation() * PrevTransform.GetRotation().Inverse()).GetShortestArcWith(FQuat::Identity).ToRotationVector() / DeltaTime;
							const FVector3f ScalarVelocity = UE::AnimDatabase::Math::VectorLogSafe(UE::AnimDatabase::Math::VectorDivMax((FVector3f)CurrTransform.GetScale3D(), (FVector3f)PrevTransform.GetScale3D())) / DeltaTime;

							InstanceData->PoseState.PrevPoseData->LocalBoneData.BoneLocations[0][BoneIdx] = (FVector3f)PrevTransform.GetLocation();
							InstanceData->PoseState.PrevPoseData->LocalBoneData.BoneRotations[0][BoneIdx] = (FQuat4f)PrevTransform.GetRotation();
							InstanceData->PoseState.PrevPoseData->LocalBoneData.BoneScales[0][BoneIdx] = (FVector3f)PrevTransform.GetScale3D();

							InstanceData->PoseState.CurrPoseData->LocalBoneData.BoneLinearVelocities[0][BoneIdx] = LinearVelocity;
							InstanceData->PoseState.CurrPoseData->LocalBoneData.BoneAngularVelocities[0][BoneIdx] = AngularVelocity;
							InstanceData->PoseState.CurrPoseData->LocalBoneData.BoneScalarVelocities[0][BoneIdx] = ScalarVelocity;

							InstanceData->PoseState.PrevPoseData->LocalBoneData.BoneLinearVelocities[0][BoneIdx] = LinearVelocity;
							InstanceData->PoseState.PrevPoseData->LocalBoneData.BoneAngularVelocities[0][BoneIdx] = AngularVelocity;
							InstanceData->PoseState.PrevPoseData->LocalBoneData.BoneScalarVelocities[0][BoneIdx] = ScalarVelocity;
						}
						else
						{
							InstanceData->PoseState.PrevPoseData->LocalBoneData.BoneLocations[0][BoneIdx] = (FVector3f)CurrTransform.GetLocation();
							InstanceData->PoseState.PrevPoseData->LocalBoneData.BoneRotations[0][BoneIdx] = (FQuat4f)CurrTransform.GetRotation();
							InstanceData->PoseState.PrevPoseData->LocalBoneData.BoneScales[0][BoneIdx] = (FVector3f)CurrTransform.GetScale3D();
						}
					}
				}
			}
			else
			{
				const FTransform ComponentRootTransform = SharedData->GetMeshTransform(Binding);

				InstanceData->PoseState.CurrPoseData->RootData.RootLocations[0] = ComponentRootTransform.GetLocation();
				InstanceData->PoseState.CurrPoseData->RootData.RootRotations[0] = ((FQuat4f)ComponentRootTransform.GetRotation()).GetNormalized();
				InstanceData->PoseState.CurrPoseData->RootData.RootScales[0] = (FVector3f)ComponentRootTransform.GetScale3D();

				InstanceData->PoseState.PrevPoseData->RootData.RootLocations[0] = ComponentRootTransform.GetLocation();
				InstanceData->PoseState.PrevPoseData->RootData.RootRotations[0] = ((FQuat4f)ComponentRootTransform.GetRotation()).GetNormalized();
				InstanceData->PoseState.PrevPoseData->RootData.RootScales[0] = (FVector3f)ComponentRootTransform.GetScale3D();
			}

			AutoEncoder->ToPoseVectors(InstanceData->PoseVector, InstanceData->PoseState.CurrPoseData->ConstView());
			AutoEncoder->ClampPoseVectors(InstanceData->PoseVector);
			AutoEncoder->NormalizePoseVectors(InstanceData->PoseVector);

			// Encode Pose Vector

			if (InstanceData->EncoderInference->GetInputSize() == InstanceData->PoseVector.Num<1>() &&
				InstanceData->EncoderInference->GetOutputSize() == InstanceData->UnnormalizedEncodedPoseVector.Num<1>())
			{
				InstanceData->EncoderInference->Evaluate(InstanceData->UnnormalizedEncodedPoseVector, InstanceData->PoseVector);
			}
			else
			{
				UE::Learning::Array::Zero(InstanceData->UnnormalizedEncodedPoseVector);
			}

			// Normalize Encoded Pose Vector

			Controller->NormalizeEncodedPoseVectors(InstanceData->EncodedPoseVector, InstanceData->UnnormalizedEncodedPoseVector);
			Controller->ClampNormalizedPoseVectorsInplace(InstanceData->EncodedPoseVector);
			UE::Learning::Array::Copy(InstanceData->NextEncodedPoseVector, InstanceData->EncodedPoseVector);
		}

		// Update Pose State

		if (SharedData->bRootFromPoseHistory && PoseHistory)
		{
			USkeleton* Skeleton = Context.GetBindingObject().Get() && Context.GetBindingObject()->GetSkeletalMeshAsset() ?
				Context.GetBindingObject()->GetSkeletalMeshAsset()->GetSkeleton() : nullptr;

			FTransform PoseRootTransform = FTransform::Identity;
			if (PoseHistory->GetTransformAtTime(0.0f, PoseRootTransform, Skeleton, 0, UE::PoseSearch::WorldSpaceIndexType))
			{
				UE::AnimDatabase::PoseData::Teleport(
					InstanceData->PoseState.CurrPoseData->RootData.View(),
					{ PoseRootTransform.GetLocation() },
					{ (FQuat4f)PoseRootTransform.GetRotation() });
			}
		}

#if WITH_EDITOR
		if (SharedData->GetbDrawDebugPoseState(Binding))
		{
			UDrawDebugLibrary::DrawDebugRotation(
				FDebugDrawer::MakeDebugDrawer(Context.GetDebugDrawInterface()),
				InstanceData->PoseState.CurrPoseData->RootData.RootLocations[0],
				((FQuat)InstanceData->PoseState.CurrPoseData->RootData.RootRotations[0]).GetNormalized().Rotator(),
				UDrawDebugLibrary::MakeDrawDebugLineStyleFromColorAndThickness(FLinearColor::White, 2.0f),
				false,
				10.0f);

			UE::AnimDatabase::PoseData::ForwardKinematics(
				InstanceData->PoseState.PoseGlobalBoneData->View(),
				InstanceData->PoseState.CurrPoseData->LocalBoneData.ConstView(),
				InstanceData->PoseState.CurrPoseData->RootData.ConstView(),
				AutoEncoder->GetBoneParents());

			UDrawDebugLibrary::DrawDebugSkeletonArrayView(
				FDebugDrawer::MakeDebugDrawer(Context.GetDebugDrawInterface()),
				InstanceData->PoseState.CurrPoseData->RootData.RootLocations[0],
				InstanceData->PoseState.CurrPoseData->RootData.RootRotations[0],
				InstanceData->PoseState.PoseGlobalBoneData->BoneLocations[0],
				InstanceData->PoseState.PoseGlobalBoneData->BoneRotations[0],
				AutoEncoder->AutoEncodedRequiredBoneIndices,
				AutoEncoder->GetBoneParents());
		}
#endif

		// Evaluate Control Encoder

		if (InstanceData->ControlVector.Num<1>() == InstanceData->ControlEncoderInference->GetInputSize() &&
			InstanceData->EncodedControlVector.Num<1>() == InstanceData->ControlEncoderInference->GetOutputSize())
		{
			InstanceData->ControlEncoderInference->Evaluate(InstanceData->EncodedControlVector, InstanceData->ControlVector);
		}
		else
		{
			UE::Learning::Array::Zero(InstanceData->EncodedControlVector);
		}

		// Evaluate Denoiser

		const float ControllerDeltaTime = 1.0 / FMath::Max(Controller->FrameRate.AsDecimal(), UE_SMALL_NUMBER);
		const float SubsampleRate = FMath::Clamp(FMath::Max(DeltaTime, ControllerDeltaTime) * Controller->FrameRate.AsDecimal(), 1, 8);

		UE::Learning::Array::Copy(InstanceData->NextEncodedPoseVector, InstanceData->EncodedPoseVector);

		if (InstanceData->DenoiserInputVector.Num<1>() == InstanceData->LOD0Inference->GetInputSize() &&
			InstanceData->DenoiserInputVector.Num<1>() == InstanceData->LOD1Inference->GetInputSize() &&
			InstanceData->DenoiserInputVector.Num<1>() == InstanceData->LOD2Inference->GetInputSize() &&
			InstanceData->EncodedPoseVectorSize == InstanceData->LOD0Inference->GetOutputSize() &&
			InstanceData->EncodedPoseVectorSize == InstanceData->LOD1Inference->GetOutputSize() &&
			InstanceData->EncodedPoseVectorSize == InstanceData->LOD2Inference->GetOutputSize())
		{
			UE::Learning::Random::SampleClippedGaussianArray(InstanceData->NextEncodedPoseVector[0], InstanceData->RandomState, 0.0f, 1.0f, 3.0f);
			Controller->ScaleSamplingNoiseInplace(InstanceData->NextEncodedPoseVector);

			UE::Learning::Array::Copy(InstanceData->DenoiserInputVector[0].Slice(0, InstanceData->EncodedPoseVectorSize), InstanceData->EncodedPoseVector[0]);
			UE::Learning::Array::Copy(InstanceData->DenoiserInputVector[0].Slice(InstanceData->EncodedPoseVectorSize, InstanceData->EncodedPoseVectorSize), InstanceData->NextEncodedPoseVector[0]);
			UE::Learning::Array::Set(InstanceData->DenoiserInputVector[0].Slice(InstanceData->EncodedPoseVectorSize * 2, 1), (SubsampleRate - 1.0f) / 7.0f);
			UE::Learning::Array::Copy(InstanceData->DenoiserInputVector[0].Slice(InstanceData->EncodedPoseVectorSize * 2 + 1, InstanceData->EncodedControlVectorSize), InstanceData->EncodedControlVector[0]);

			switch (SharedData->GetLODLevel(Binding))
			{
			default:
			case 0: InstanceData->LOD0Inference->Evaluate(InstanceData->NextEncodedPoseVector, InstanceData->DenoiserInputVector); break;
			case 1: InstanceData->LOD1Inference->Evaluate(InstanceData->NextEncodedPoseVector, InstanceData->DenoiserInputVector); break;
			case 2: InstanceData->LOD2Inference->Evaluate(InstanceData->NextEncodedPoseVector, InstanceData->DenoiserInputVector); break;
			}

			Controller->ClampNormalizedPoseVectorsInplace(InstanceData->NextEncodedPoseVector);
		}
		else
		{
			UE::Learning::Array::Zero(InstanceData->NextEncodedPoseVector);
		}

		// Interpolate / Extrapolate using Delta Time Ratio

		if (DeltaTime < ControllerDeltaTime)
		{
			UE::AnimDatabase::Math::LerpToTargetInplace(
				InstanceData->EncodedPoseVector,
				InstanceData->NextEncodedPoseVector,
				DeltaTime * Controller->FrameRate.AsDecimal());
		}
		else
		{
			UE::Learning::Array::Copy(InstanceData->EncodedPoseVector, InstanceData->NextEncodedPoseVector);
		}

		Controller->ClampNormalizedPoseVectorsInplace(InstanceData->EncodedPoseVector);

		// Evaluate Decoder

		Controller->DenormalizeEncodedPoseVectors(InstanceData->UnnormalizedEncodedPoseVector, InstanceData->EncodedPoseVector);

		if (InstanceData->DecoderInference->GetInputSize() == InstanceData->UnnormalizedEncodedPoseVector.Num<1>() &&
			InstanceData->DecoderInference->GetOutputSize() == InstanceData->PoseVector.Num<1>())
		{
			InstanceData->DecoderInference->Evaluate(InstanceData->PoseVector, InstanceData->UnnormalizedEncodedPoseVector);
		}
		else
		{
			UE::Learning::Array::Zero(InstanceData->PoseVector);
		}

		// Update Prev Pose Data

		*InstanceData->PoseState.PrevPoseData = *InstanceData->PoseState.CurrPoseData;

		// Update Curr Pose Data

		const FTransform PoseRootTransform = SharedData->GetMeshTransform(Binding);

		AutoEncoder->DenormalizePoseVectors(InstanceData->PoseVector);
		AutoEncoder->ClampPoseVectors(InstanceData->PoseVector);
		AutoEncoder->FromPoseVectors(InstanceData->OutputPoseData.View(), InstanceData->PoseVector,
			{ PoseRootTransform.GetLocation() },
			{ ((FQuat4f)PoseRootTransform.GetRotation()).GetNormalized() });

		InstanceData->PoseState.CurrPoseData->RootData = InstanceData->OutputPoseData.RootData;
		InstanceData->PoseState.CurrPoseData->AttributeData = InstanceData->OutputPoseData.AttributeData;

		if (InstanceData->bPoseStateRequiresReset)
		{
			InstanceData->PoseState.CurrPoseData->LocalBoneData = InstanceData->OutputPoseData.LocalBoneData;
		}
		else
		{
			UE::AnimDatabase::PoseData::DampInplaceUsingAdaptiveVelocityIntegrationMix(
				InstanceData->PoseState.CurrPoseData->LocalBoneData.View(),
				InstanceData->OutputPoseData.LocalBoneData.ConstView(),
				DeltaTime,
				SharedData->GetMinPoseSmoothingTime(Binding),
				SharedData->GetMaxPoseSmoothingTime(Binding));
		}

		// Update Delta Time

		InstanceData->PoseState.DeltaTime = DeltaTime;

		// Update Notifies

		InstanceData->AnimNotifyEvents.Reset();

		const int32 AnimNotifyNum = FMath::Min(SharedData->AnimNotifyAttributeNames.Num(), SharedData->AnimNotifyClasses.Num());

		for (int32 AnimNotifyIdx = 0; AnimNotifyIdx < AnimNotifyNum; AnimNotifyIdx++)
		{
			if (!SharedData->AnimNotifyClasses[AnimNotifyIdx]) { continue; }

			const int32 AttributeIdx = AutoEncoder->FindAttributeIndex(SharedData->AnimNotifyAttributeNames[AnimNotifyIdx]);
			if (AttributeIdx == INDEX_NONE)
			{
				continue;
			}

			if (AutoEncoder->GetAttributeType(AttributeIdx) != EAnimDatabaseAttributeType::Event)
			{
				continue;
			}

			if (!InstanceData->PoseState.PrevPoseData->AttributeData.GetAttributeActive(0, AttributeIdx) ||
				!InstanceData->PoseState.CurrPoseData->AttributeData.GetAttributeActive(0, AttributeIdx))
			{
				continue;
			}

			bool bPrevTimeUntilEventKnown = false;
			bool bCurrTimeUntilEventKnown = false;
			float PrevTimeUntilEvent = UE_MAX_FLT;
			float CurrTimeUntilEvent = UE_MAX_FLT;
			InstanceData->PoseState.PrevPoseData->AttributeData.GetEvent(bPrevTimeUntilEventKnown, PrevTimeUntilEvent, 0, AttributeIdx);
			InstanceData->PoseState.CurrPoseData->AttributeData.GetEvent(bCurrTimeUntilEventKnown, CurrTimeUntilEvent, 0, AttributeIdx);

			if (bPrevTimeUntilEventKnown &&
				bCurrTimeUntilEventKnown &&
				PrevTimeUntilEvent > 0.0f &&
				CurrTimeUntilEvent < 0.0f &&
				FMath::Abs(PrevTimeUntilEvent - CurrTimeUntilEvent) < 0.1f)
			{
				FAnimNotifyEvent& NotifyEvent = InstanceData->AnimNotifyEvents.AddDefaulted_GetRef();
				NotifyEvent.Notify = SharedData->AnimNotifyClasses[AnimNotifyIdx]->GetDefaultObject<UAnimNotify>();
				NotifyEvent.NotifyName = AutoEncoder->GetAttributeName(AttributeIdx);
			}
		}

		const int32 AnimNotifyStateNum = FMath::Min(SharedData->AnimNotifyStateAttributeNames.Num(), SharedData->AnimNotifyStateClasses.Num());

		for (int32 AnimNotifyStateIdx = 0; AnimNotifyStateIdx < AnimNotifyStateNum; AnimNotifyStateIdx++)
		{
			if (!SharedData->AnimNotifyStateClasses[AnimNotifyStateIdx]) { continue; }

			const int32 AttributeIdx = AutoEncoder->FindAttributeIndex(SharedData->AnimNotifyStateAttributeNames[AnimNotifyStateIdx]);
			if (AttributeIdx == INDEX_NONE)
			{
				continue;
			}

			if (AutoEncoder->GetAttributeType(AttributeIdx) != EAnimDatabaseAttributeType::Bool)
			{
				continue;
			}

			if (!InstanceData->PoseState.CurrPoseData->AttributeData.GetAttributeActive(0, AttributeIdx))
			{
				continue;
			}

			if (InstanceData->PoseState.CurrPoseData->AttributeData.GetBool(0, AttributeIdx))
			{
				FAnimNotifyEvent& NotifyEvent = InstanceData->AnimNotifyEvents.AddDefaulted_GetRef();
				NotifyEvent.NotifyStateClass = SharedData->AnimNotifyStateClasses[AnimNotifyStateIdx]->GetDefaultObject<UAnimNotifyState>();
				NotifyEvent.NotifyName = AutoEncoder->GetAttributeName(AttributeIdx);
			}
		}

		// Pose Reset no longer required

		InstanceData->bPoseStateRequiresReset = false;
	}

	void FAnimGenControllerTrait::PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();

		if (InstanceData->ActiveController && InstanceData->PoseState.IsValid() && InstanceData->bControlsValid)
		{
			check(InstanceData->ActiveController->IsValid());

			Context.AppendTask(FAnimGenPushPoseFromPoseState::Make(
				InstanceData->PoseState, 
				SharedData->CurveAttributes,
				InstanceData->ActiveController->AutoEncoder->GetAttributeNames(),
				InstanceData->ActiveController->AutoEncoder->GetBoneNames()));
		}
		else
		{
			Context.AppendTask(FAnimNextPushReferenceKeyframeTask::MakeFromSkeleton());
		}
	}

	void FAnimGenControllerTrait::AddReferencedObjects(const FExecutionContext& Context, const TTraitBinding<IGarbageCollection>& Binding, FReferenceCollector& Collector) const
	{
		IGarbageCollection::AddReferencedObjects(Context, Binding, Collector);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		Collector.AddReferencedObject(InstanceData->ActiveController);
	}

	void FAnimGenControllerTrait::GetNotifies(FExecutionContext& Context, const TTraitBinding<INotifySource>& Binding, float StartPosition, float Duration, bool bLooping, TArray<FAnimNotifyEventReference>& OutNotifies) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		check(InstanceData);

		const int32 AnimNotifyEventNum = InstanceData->AnimNotifyEvents.Num();
		for (int32 AnimNotifyEventIdx = 0; AnimNotifyEventIdx < AnimNotifyEventNum; AnimNotifyEventIdx++)
		{
			OutNotifies.Emplace(&InstanceData->AnimNotifyEvents[AnimNotifyEventIdx], Context.GetHostObject());
		}
	}
}
