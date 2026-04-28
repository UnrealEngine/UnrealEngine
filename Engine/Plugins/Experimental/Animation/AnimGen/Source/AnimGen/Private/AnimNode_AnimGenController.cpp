// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode_AnimGenController.h"

#include "AnimGenAutoEncoder.h"
#include "AnimGenControl.h"
#include "AnimGenLog.h"
#include "AnimGenController.h"
#include "AnimGenBehavior.h"

#include "AnimDatabaseMath.h"
#include "AnimDatabasePose.h"

#include "LearningRandom.h"
#include "LearningObservation.h"
#include "LearningNeuralNetwork.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimCurveUtils.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/AnimRootMotionProvider.h"
#include "Animation/BuiltInAttributeTypes.h"

#include "PoseSearch/PoseSearchHistory.h"
#include "PoseSearch/PoseHistoryProvider.h"

#include "DrawDebugLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNode_AnimGenController)

#define LOCTEXT_NAMESPACE "AnimNode_AnimGenController"

void FAnimNode_AnimGenController::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Initialize_AnyThread);

	FAnimNode_Base::Initialize_AnyThread(Context);
	
	GetEvaluateGraphExposedInputs().Execute(Context);

	RandomState = Seed;
	RootMotionProvider = UE::Anim::IAnimRootMotionProvider::Get();
}

void FAnimNode_AnimGenController::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Update_AnyThread);

	TRACE_CPUPROFILER_EVENT_SCOPE(FAnimNode_AnimGenController::Update_AnyThread);

	FAnimNode_Base::Update_AnyThread(Context);

	const float DeltaTime = Context.GetDeltaTime();

	bPoseStateRequiresReset = bPoseStateRequiresReset || (bResetOnBecomingRelevant &&
		UpdateCounter.HasEverBeenUpdated() &&
		!UpdateCounter.WasSynchronizedCounter(Context.AnimInstanceProxy->GetUpdateCounter()));

	UpdateCounter.SynchronizeWith(Context.AnimInstanceProxy->GetUpdateCounter());

	GetEvaluateGraphExposedInputs().Execute(Context);

	// Update Active Controller

	if (!Controller || !Controller->IsValid()) { ActiveController = nullptr; return; }

	// Controller has changed so reset internal state

	if (Controller != ActiveController || 
		!PoseState.IsValid() || 
		PoseVectorSize != ActiveController->AutoEncoder->GetPoseVectorSize() ||
		EncodedPoseVectorSize != ActiveController->AutoEncoder->GetEncodingSize() ||
		ControlSchemaHash != UE::Learning::Observation::GetSchemaObjectsCompatibilityHash(
			ActiveController->ControlSchema.ObservationSchema->Schema, 
			ActiveController->ControlSchemaElement.SchemaElement) ||
		ControlVectorSize != ActiveController->ControlSchema.ObservationSchema->Schema.GetObservationVectorSize(ActiveController->ControlSchemaElement.SchemaElement) ||
		EncodedControlVectorSize != ActiveController->ControlSchema.ObservationSchema->Schema.GetEncodedVectorSize(ActiveController->ControlSchemaElement.SchemaElement) ||
		ControlDistributionVectorSize != ActiveController->ControlSchema.ObservationSchema->Schema.GetObservationDistributionVectorSize(ActiveController->ControlSchemaElement.SchemaElement))
	{
		// Update Active Controller

		ActiveController = Controller;

		// Get Control Schema

		const FAnimGenControlSchema& ControlSchema = ActiveController->ControlSchema;
		const FAnimGenControlSchemaElement& ControlSchemaElement = ActiveController->ControlSchemaElement;
		check(ControlSchema.ObservationSchema.IsValid() && ControlSchema.ObservationSchema->Schema.IsValid(ControlSchemaElement.SchemaElement));

		ControlSchemaHash = UE::Learning::Observation::GetSchemaObjectsCompatibilityHash(ControlSchema.ObservationSchema->Schema, ControlSchemaElement.SchemaElement);
		ControlVectorSize = ControlSchema.ObservationSchema->Schema.GetObservationVectorSize(ControlSchemaElement.SchemaElement);
		EncodedControlVectorSize = ControlSchema.ObservationSchema->Schema.GetEncodedVectorSize(ControlSchemaElement.SchemaElement);
		ControlDistributionVectorSize = ControlSchema.ObservationSchema->Schema.GetObservationDistributionVectorSize(ControlSchemaElement.SchemaElement);

		ControlVector.SetNumUninitialized({ 1, ControlVectorSize });
		EncodedControlVector.SetNumUninitialized({ 1, EncodedControlVectorSize });
		UE::Learning::Array::Zero(ControlVector);
		UE::Learning::Array::Zero(EncodedControlVector);

		// Get Networks

		check(ActiveController->ControlEncoderNetwork);
		check(ActiveController->LOD0Network);
		check(ActiveController->LOD1Network);
		check(ActiveController->LOD2Network);

		ControlEncoderInference = Controller->ControlEncoderNetwork->GetNetwork()->CreateInferenceObject(1);
		LOD0Inference = Controller->LOD0Network->GetNetwork()->CreateInferenceObject(1);
		LOD1Inference = Controller->LOD1Network->GetNetwork()->CreateInferenceObject(1);
		LOD2Inference = Controller->LOD2Network->GetNetwork()->CreateInferenceObject(1);

		check(ActiveController->AutoEncoder);
		EncoderInference = ActiveController->AutoEncoder->EncoderNetwork->GetNetwork()->CreateInferenceObject(1);
		DecoderInference = ActiveController->AutoEncoder->DecoderNetwork->GetNetwork()->CreateInferenceObject(1);

		// Reset Pose State

		const int32 BoneNum = ActiveController->AutoEncoder->GetBoneNum();

		PoseState = UAnimDatabasePoseStateLibrary::MakePoseState();
		PoseState.PrevPoseData->RootData.Resize(1);
		PoseState.PrevPoseData->LocalBoneData.Resize(1, BoneNum);
		PoseState.PrevPoseData->AttributeData.Resize(1, ActiveController->AutoEncoder->GetAttributeTypes());
		ActiveController->AutoEncoder->SetDefaultPoseData(PoseState.PrevPoseData->View());

		PoseState.CurrPoseData->RootData.Resize(1);
		PoseState.CurrPoseData->LocalBoneData.Resize(1, BoneNum);
		PoseState.CurrPoseData->AttributeData.Resize(1, ActiveController->AutoEncoder->GetAttributeTypes());
		ActiveController->AutoEncoder->SetDefaultPoseData(PoseState.CurrPoseData->View());

		PoseState.PoseGlobalBoneData->Resize(1, ActiveController->AutoEncoder->GetBoneNum());

		OutputPoseData.Resize(1, ActiveController->AutoEncoder->GetBoneNum(), ActiveController->AutoEncoder->GetAttributeTypes());
		ActiveController->AutoEncoder->SetDefaultPoseData(OutputPoseData.View());

		// Compute Pose Vector

		PoseVectorSize = ActiveController->AutoEncoder->GetPoseVectorSize();
		EncodedPoseVectorSize = ActiveController->AutoEncoder->GetEncodingSize();

		PoseVector.SetNumUninitialized({ 1, PoseVectorSize });
		UnnormalizedEncodedPoseVector.SetNumUninitialized({ 1, EncodedPoseVectorSize });
		EncodedPoseVector.SetNumUninitialized({ 1, EncodedPoseVectorSize });
		NextEncodedPoseVector.SetNumUninitialized({ 1, EncodedPoseVectorSize });
		DenoiserInputVector.SetNumUninitialized({ 1, EncodedPoseVectorSize * 2 + 1 + EncodedControlVectorSize });
		UE::Learning::Array::Zero(PoseVector);
		UE::Learning::Array::Zero(UnnormalizedEncodedPoseVector);
		UE::Learning::Array::Zero(EncodedPoseVector);
		UE::Learning::Array::Zero(NextEncodedPoseVector);
		UE::Learning::Array::Zero(DenoiserInputVector);

		// Pose Needs Reset

		bPoseStateRequiresReset = true;
	}

	// Check Controls are Valid

	const FAnimGenControlSchema& ControlSchema = ActiveController->ControlSchema;
	const FAnimGenControlSchemaElement& ControlSchemaElement = ActiveController->ControlSchemaElement;
	check(ControlSchema.IsValid() && ControlSchema.IsElementValid(ControlSchemaElement));

	if (!UAnimGenControls::ValidateControlObjectMatchesSchema(
		ControlSchema,
		ControlSchemaElement,
		ControlObject,
		ControlObjectElement))
	{
		if (ControlObject.IsValid())
		{
			FWriteScopeLock ObjectLock(ControlObject.ObservationObject->Lock);

			ControlObject.ObservationObject->Object.Reset();
		}

		bPoseStateRequiresReset = true;
		bControlsValid = false;
		return;
	}

	// Set Control Vector

	{
		FReadScopeLock ObjectLock(ControlObject.ObservationObject->Lock);

		if (ControlObject.IsValid() && ControlObject.IsElementValid(ControlObjectElement))
		{
			UE::Learning::Observation::SetVectorFromObject(
				ControlVector[0],
				ControlSchema.ObservationSchema->Schema,
				ControlSchemaElement.SchemaElement,
				ControlObject.ObservationObject->Object,
				ControlObjectElement.ObjectElement);

			bControlsValid = true;
		}
		else
		{
			bPoseStateRequiresReset = true;
			bControlsValid = false;
			return;
		}
	}

	// Reset Control Object

	{
		FWriteScopeLock ObjectLock(ControlObject.ObservationObject->Lock);

		ControlObject.ObservationObject->Object.Reset();
	}


	// Clamp Control Vectors

	UE::Learning::Observation::ClampToObservationDistributionMinMax(
		ControlVector[0],
		ActiveController->ControlVectorDistributionMins,
		ActiveController->ControlVectorDistributionMaxs,
		ControlSchema.ObservationSchema->Schema,
		ControlSchemaElement.SchemaElement);

	// Get Instance Data

	check(ActiveController->IsValid());
	check(PoseState.IsValid());

	UAnimGenAutoEncoder* AutoEncoder = ActiveController->AutoEncoder;

	check(ActiveController);
	check(AutoEncoder);

	const UE::PoseSearch::FPoseHistoryProvider* PoseHistoryProvider = Context.GetMessage<UE::PoseSearch::FPoseHistoryProvider>();
	const UE::PoseSearch::IPoseHistory* PoseHistory = PoseHistoryProvider ? PoseHistoryProvider->GetPoseHistoryPtr() : nullptr;

	// Reset Pose

	if (bPoseStateRequiresReset)
	{
		// Set to default

		AutoEncoder->SetDefaultPoseData(PoseState.PrevPoseData->View());
		AutoEncoder->SetDefaultPoseData(PoseState.CurrPoseData->View());

		// Reset Using Pose History

		if (PoseHistory)
		{
			// Reset Root

			FTransform CurrRootTransform = FTransform::Identity;

			if (PoseHistory->GetTransformAtTime(0.0f, CurrRootTransform, Context.AnimInstanceProxy->GetSkeleton(), 0, UE::PoseSearch::WorldSpaceIndexType))
			{
				PoseState.CurrPoseData->RootData.RootLocations[0] = CurrRootTransform.GetLocation();
				PoseState.CurrPoseData->RootData.RootRotations[0] = ((FQuat4f)CurrRootTransform.GetRotation()).GetNormalized();
				PoseState.CurrPoseData->RootData.RootScales[0] = (FVector3f)CurrRootTransform.GetScale3D();

				FTransform PrevRootTransform = FTransform::Identity;

				if (DeltaTime > UE_SMALL_NUMBER &&
					PoseHistory->GetTransformAtTime(-DeltaTime, PrevRootTransform, Context.AnimInstanceProxy->GetSkeleton(), 0, UE::PoseSearch::WorldSpaceIndexType))
				{
					const FVector3f RootLinearVelocity = (FVector3f)(CurrRootTransform.GetLocation() - PrevRootTransform.GetLocation()) / DeltaTime;
					const FVector3f RootAngularVelocity = (FVector3f)(CurrRootTransform.GetRotation() * PrevRootTransform.GetRotation().Inverse()).GetShortestArcWith(FQuat::Identity).ToRotationVector() / DeltaTime;
					const FVector3f RootScalarVelocity = UE::AnimDatabase::Math::VectorLogSafe(UE::AnimDatabase::Math::VectorDivMax((FVector3f)CurrRootTransform.GetScale3D(), (FVector3f)PrevRootTransform.GetScale3D())) / DeltaTime;

					PoseState.PrevPoseData->RootData.RootLocations[0] = PrevRootTransform.GetLocation();
					PoseState.PrevPoseData->RootData.RootRotations[0] = ((FQuat4f)PrevRootTransform.GetRotation()).GetNormalized();
					PoseState.PrevPoseData->RootData.RootScales[0] = (FVector3f)PrevRootTransform.GetScale3D();

					PoseState.CurrPoseData->RootData.RootLinearVelocities[0] = RootLinearVelocity;
					PoseState.CurrPoseData->RootData.RootAngularVelocities[0] = RootAngularVelocity;
					PoseState.CurrPoseData->RootData.RootScalarVelocities[0] = RootScalarVelocity;

					PoseState.PrevPoseData->RootData.RootLinearVelocities[0] = RootLinearVelocity;
					PoseState.PrevPoseData->RootData.RootAngularVelocities[0] = RootAngularVelocity;
					PoseState.PrevPoseData->RootData.RootScalarVelocities[0] = RootScalarVelocity;
				}
				else
				{
					PoseState.PrevPoseData->RootData.RootLocations[0] = CurrRootTransform.GetLocation();
					PoseState.PrevPoseData->RootData.RootRotations[0] = ((FQuat4f)CurrRootTransform.GetRotation()).GetNormalized();
					PoseState.PrevPoseData->RootData.RootScales[0] = (FVector3f)CurrRootTransform.GetScale3D();
				}
			}
			else
			{
				const FTransform ComponentRootTransform = Context.AnimInstanceProxy->GetComponentTransform();

				PoseState.CurrPoseData->RootData.RootLocations[0] = ComponentRootTransform.GetLocation();
				PoseState.CurrPoseData->RootData.RootRotations[0] = ((FQuat4f)ComponentRootTransform.GetRotation()).GetNormalized();
				PoseState.CurrPoseData->RootData.RootScales[0] = (FVector3f)ComponentRootTransform.GetScale3D();

				PoseState.PrevPoseData->RootData.RootLocations[0] = ComponentRootTransform.GetLocation();
				PoseState.PrevPoseData->RootData.RootRotations[0] = ((FQuat4f)ComponentRootTransform.GetRotation()).GetNormalized();
				PoseState.PrevPoseData->RootData.RootScales[0] = (FVector3f)ComponentRootTransform.GetScale3D();
			}

			// Reset Bones

			const int32 BoneNum = AutoEncoder->GetBoneNum();

			// We iterate from 1 to ignore "root" bone since that will be adjusted by root offset bone
			for (int32 BoneIdx = 1; BoneIdx < BoneNum; BoneIdx++)
			{
				const int32 ParentIdx = ActiveController->AutoEncoder->GetBoneParents()[BoneIdx];
				if (ParentIdx == INDEX_NONE) { continue; }

				const int32 SkeletonBoneIdx = Context.AnimInstanceProxy->GetSkeleton()->GetReferenceSkeleton().FindBoneIndex(ActiveController->AutoEncoder->GetBoneName(BoneIdx));
				const int32 SkeletonParentIdx = Context.AnimInstanceProxy->GetSkeleton()->GetReferenceSkeleton().FindBoneIndex(ActiveController->AutoEncoder->GetBoneName(ParentIdx));
				if (SkeletonBoneIdx == INDEX_NONE || SkeletonParentIdx == INDEX_NONE) { continue; }

				FTransform CurrBoneTransform = FTransform::Identity;
				FTransform CurrParentTransform = FTransform::Identity;

				if (PoseHistory->GetTransformAtTime(0.0f, CurrBoneTransform, Context.AnimInstanceProxy->GetSkeleton(), SkeletonBoneIdx) &&
					PoseHistory->GetTransformAtTime(0.0f, CurrParentTransform, Context.AnimInstanceProxy->GetSkeleton(), SkeletonParentIdx))
				{
					FTransform CurrTransform = CurrBoneTransform * CurrParentTransform.Inverse();

					PoseState.CurrPoseData->LocalBoneData.BoneLocations[0][BoneIdx] = (FVector3f)CurrTransform.GetLocation();
					PoseState.CurrPoseData->LocalBoneData.BoneRotations[0][BoneIdx] = (FQuat4f)CurrTransform.GetRotation();
					PoseState.CurrPoseData->LocalBoneData.BoneScales[0][BoneIdx] = (FVector3f)CurrTransform.GetScale3D();

					FTransform PrevBoneTransform = FTransform::Identity;
					FTransform PrevParentTransform = FTransform::Identity;

					if (DeltaTime > UE_SMALL_NUMBER &&
						PoseHistory->GetTransformAtTime(-DeltaTime, PrevBoneTransform, Context.AnimInstanceProxy->GetSkeleton(), SkeletonBoneIdx) &&
						PoseHistory->GetTransformAtTime(-DeltaTime, PrevParentTransform, Context.AnimInstanceProxy->GetSkeleton(), SkeletonParentIdx))
					{
						FTransform PrevTransform = PrevBoneTransform * PrevParentTransform.Inverse();

						const FVector3f LinearVelocity = (FVector3f)(CurrTransform.GetLocation() - PrevTransform.GetLocation()) / DeltaTime;
						const FVector3f AngularVelocity = (FVector3f)(CurrTransform.GetRotation() * PrevTransform.GetRotation().Inverse()).GetShortestArcWith(FQuat::Identity).ToRotationVector() / DeltaTime;
						const FVector3f ScalarVelocity = UE::AnimDatabase::Math::VectorLogSafe(UE::AnimDatabase::Math::VectorDivMax((FVector3f)CurrTransform.GetScale3D(), (FVector3f)PrevTransform.GetScale3D())) / DeltaTime;

						PoseState.PrevPoseData->LocalBoneData.BoneLocations[0][BoneIdx] = (FVector3f)PrevTransform.GetLocation();
						PoseState.PrevPoseData->LocalBoneData.BoneRotations[0][BoneIdx] = (FQuat4f)PrevTransform.GetRotation();
						PoseState.PrevPoseData->LocalBoneData.BoneScales[0][BoneIdx] = (FVector3f)PrevTransform.GetScale3D();

						PoseState.CurrPoseData->LocalBoneData.BoneLinearVelocities[0][BoneIdx] = LinearVelocity;
						PoseState.CurrPoseData->LocalBoneData.BoneAngularVelocities[0][BoneIdx] = AngularVelocity;
						PoseState.CurrPoseData->LocalBoneData.BoneScalarVelocities[0][BoneIdx] = ScalarVelocity;

						PoseState.PrevPoseData->LocalBoneData.BoneLinearVelocities[0][BoneIdx] = LinearVelocity;
						PoseState.PrevPoseData->LocalBoneData.BoneAngularVelocities[0][BoneIdx] = AngularVelocity;
						PoseState.PrevPoseData->LocalBoneData.BoneScalarVelocities[0][BoneIdx] = ScalarVelocity;
					}
					else
					{
						PoseState.PrevPoseData->LocalBoneData.BoneLocations[0][BoneIdx] = (FVector3f)CurrTransform.GetLocation();
						PoseState.PrevPoseData->LocalBoneData.BoneRotations[0][BoneIdx] = (FQuat4f)CurrTransform.GetRotation();
						PoseState.PrevPoseData->LocalBoneData.BoneScales[0][BoneIdx] = (FVector3f)CurrTransform.GetScale3D();
					}
				}
			}
		}
		else
		{
			const FTransform ComponentRootTransform = Context.AnimInstanceProxy->GetComponentTransform();

			PoseState.CurrPoseData->RootData.RootLocations[0] = ComponentRootTransform.GetLocation();
			PoseState.CurrPoseData->RootData.RootRotations[0] = ((FQuat4f)ComponentRootTransform.GetRotation()).GetNormalized();
			PoseState.CurrPoseData->RootData.RootScales[0] = (FVector3f)ComponentRootTransform.GetScale3D();

			PoseState.PrevPoseData->RootData.RootLocations[0] = ComponentRootTransform.GetLocation();
			PoseState.PrevPoseData->RootData.RootRotations[0] = ((FQuat4f)ComponentRootTransform.GetRotation()).GetNormalized();
			PoseState.PrevPoseData->RootData.RootScales[0] = (FVector3f)ComponentRootTransform.GetScale3D();
		}

		AutoEncoder->ToPoseVectors(PoseVector, PoseState.CurrPoseData->ConstView());
		AutoEncoder->ClampPoseVectors(PoseVector);
		AutoEncoder->NormalizePoseVectors(PoseVector);

		// Encode Pose Vector

		if (EncoderInference->GetInputSize() == PoseVector.Num<1>() &&
			EncoderInference->GetOutputSize() == UnnormalizedEncodedPoseVector.Num<1>())
		{
			EncoderInference->Evaluate(UnnormalizedEncodedPoseVector, PoseVector);
		}
		else
		{
			UE::Learning::Array::Zero(UnnormalizedEncodedPoseVector);
		}

		// Normalize Encoded Pose Vector

		ActiveController->NormalizeEncodedPoseVectors(EncodedPoseVector, UnnormalizedEncodedPoseVector);
		ActiveController->ClampNormalizedPoseVectorsInplace(EncodedPoseVector);
		UE::Learning::Array::Copy(NextEncodedPoseVector, EncodedPoseVector);
	}

	// Update Pose State and perform FK

	if (bRootFromPoseHistory && PoseHistory)
	{
		FTransform PoseRootTransform = FTransform::Identity;
		if (PoseHistory->GetTransformAtTime(0.0f, PoseRootTransform, Context.AnimInstanceProxy->GetSkeleton(), 0, UE::PoseSearch::WorldSpaceIndexType))
		{
			UE::AnimDatabase::PoseData::Teleport(
				PoseState.CurrPoseData->RootData.View(),
				{ PoseRootTransform.GetLocation() },
				{ (FQuat4f)PoseRootTransform.GetRotation() });
		}
	}

#if WITH_EDITOR
	if (bDrawDebugPoseState)
	{
		UDrawDebugLibrary::DrawDebugTransform(
			FDebugDrawer::MakeDebugDrawer(Context.AnimInstanceProxy),
			Context.AnimInstanceProxy->GetComponentTransform(),
			UDrawDebugLibrary::MakeDrawDebugLineStyleFromColorAndThickness(FLinearColor::White, 2.0f),
			false,
			10.0f);

		UDrawDebugLibrary::DrawDebugRotation(
			FDebugDrawer::MakeDebugDrawer(Context.AnimInstanceProxy),
			PoseState.CurrPoseData->RootData.RootLocations[0],
			((FQuat)PoseState.CurrPoseData->RootData.RootRotations[0]).GetNormalized().Rotator(),
			UDrawDebugLibrary::MakeDrawDebugLineStyleFromColorAndThickness(FLinearColor::White, 2.0f),
			false,
			10.0f);

		UE::AnimDatabase::PoseData::ForwardKinematics(
			PoseState.PoseGlobalBoneData->View(),
			PoseState.CurrPoseData->LocalBoneData.ConstView(),
			PoseState.CurrPoseData->RootData.ConstView(), 
			ActiveController->AutoEncoder->GetBoneParents());

		UDrawDebugLibrary::DrawDebugSkeletonArrayView(
			FDebugDrawer::MakeDebugDrawer(Context.AnimInstanceProxy),
			PoseState.CurrPoseData->RootData.RootLocations[0],
			PoseState.CurrPoseData->RootData.RootRotations[0],
			PoseState.PoseGlobalBoneData->BoneLocations[0],
			PoseState.PoseGlobalBoneData->BoneRotations[0],
			AutoEncoder->AutoEncodedRequiredBoneIndices,
			ActiveController->AutoEncoder->GetBoneParents());
	}
#endif

	// Evaluate Control Encoder

	if (ControlVector.Num<1>() == ControlEncoderInference->GetInputSize() &&
		EncodedControlVector.Num<1>() == ControlEncoderInference->GetOutputSize())
	{
		ControlEncoderInference->Evaluate(EncodedControlVector, ControlVector);
	}
	else
	{
		UE::Learning::Array::Zero(EncodedControlVector);
	}

	// Evaluate Denoiser

	const float ControllerDeltaTime = 1.0 / FMath::Max(ActiveController->FrameRate.AsDecimal(), UE_SMALL_NUMBER);
	const float SubsampleRate = FMath::Clamp(FMath::Max(DeltaTime, ControllerDeltaTime) * ActiveController->FrameRate.AsDecimal(), 1, 8);

	UE::Learning::Array::Copy(NextEncodedPoseVector, EncodedPoseVector);

	if (DenoiserInputVector.Num<1>() == LOD0Inference->GetInputSize() &&
		DenoiserInputVector.Num<1>() == LOD1Inference->GetInputSize() &&
		DenoiserInputVector.Num<1>() == LOD2Inference->GetInputSize() &&
		EncodedPoseVectorSize == LOD0Inference->GetOutputSize() &&
		EncodedPoseVectorSize == LOD1Inference->GetOutputSize() &&
		EncodedPoseVectorSize == LOD2Inference->GetOutputSize())
	{
		UE::Learning::Random::SampleClippedGaussianArray(NextEncodedPoseVector[0], RandomState, 0.0f, 1.0f, 3.0f);
		ActiveController->ScaleSamplingNoiseInplace(NextEncodedPoseVector);

		UE::Learning::Array::Copy(DenoiserInputVector[0].Slice(0, EncodedPoseVectorSize), EncodedPoseVector[0]);
		UE::Learning::Array::Copy(DenoiserInputVector[0].Slice(EncodedPoseVectorSize, EncodedPoseVectorSize), NextEncodedPoseVector[0]);
		UE::Learning::Array::Set(DenoiserInputVector[0].Slice(EncodedPoseVectorSize * 2, 1), (SubsampleRate - 1.0f) / 7.0f);
		UE::Learning::Array::Copy(DenoiserInputVector[0].Slice(EncodedPoseVectorSize * 2 + 1, EncodedControlVectorSize), EncodedControlVector[0]);

		switch (LODLevel)
		{
		default:
		case 0: LOD0Inference->Evaluate(NextEncodedPoseVector, DenoiserInputVector); break;
		case 1: LOD1Inference->Evaluate(NextEncodedPoseVector, DenoiserInputVector); break;
		case 2: LOD2Inference->Evaluate(NextEncodedPoseVector, DenoiserInputVector); break;
		}

		ActiveController->ClampNormalizedPoseVectorsInplace(NextEncodedPoseVector);
	}
	else
	{
		UE::Learning::Array::Zero(NextEncodedPoseVector);
	}

	// Interpolate / Extrapolate using Delta Time Ratio

	if (DeltaTime < ControllerDeltaTime)
	{
		UE::AnimDatabase::Math::LerpToTargetInplace(
			EncodedPoseVector,
			NextEncodedPoseVector,
			DeltaTime * ActiveController->FrameRate.AsDecimal());
	}
	else
	{
		UE::Learning::Array::Copy(EncodedPoseVector, NextEncodedPoseVector);
	}

	ActiveController->ClampNormalizedPoseVectorsInplace(EncodedPoseVector);

	// Evaluate Decoder

	ActiveController->DenormalizeEncodedPoseVectors(UnnormalizedEncodedPoseVector, EncodedPoseVector);

	if (DecoderInference->GetInputSize() == UnnormalizedEncodedPoseVector.Num<1>() &&
		DecoderInference->GetOutputSize() == PoseVector.Num<1>())
	{
		DecoderInference->Evaluate(PoseVector, UnnormalizedEncodedPoseVector);
	}
	else
	{
		UE::Learning::Array::Zero(PoseVector);
	}

	// Update Previous Pose

	*PoseState.PrevPoseData = *PoseState.CurrPoseData;

	// Update Pose

	FTransform PoseRootTransform = Context.AnimInstanceProxy->GetComponentTransform();

	AutoEncoder->DenormalizePoseVectors(PoseVector);
	AutoEncoder->ClampPoseVectors(PoseVector);
	AutoEncoder->FromPoseVectors(OutputPoseData.View(), PoseVector,
		{ PoseRootTransform.GetLocation() },
		{ (FQuat4f)PoseRootTransform.GetRotation() });

	PoseState.CurrPoseData->RootData = OutputPoseData.RootData;

	if (bPoseStateRequiresReset)
	{
		PoseState.CurrPoseData->LocalBoneData = OutputPoseData.LocalBoneData;
		PoseState.CurrPoseData->AttributeData = OutputPoseData.AttributeData;
	}
	else
	{
		UE::AnimDatabase::PoseData::DampInplaceUsingAdaptiveVelocityIntegrationMix(
			PoseState.CurrPoseData->LocalBoneData.View(),
			OutputPoseData.LocalBoneData.ConstView(),
			DeltaTime,
			MinPoseSmoothingTime,
			MaxPoseSmoothingTime);

		UE::AnimDatabase::PoseData::DampAttributesInPlace(
			PoseState.CurrPoseData->AttributeData.View(),
			OutputPoseData.AttributeData.ConstView(),
			DeltaTime,
			AttributeSmoothingTime);
	}

	// Update Delta Time

	PoseState.DeltaTime = DeltaTime;

	// Write Anim Notifies

	AnimNotifyEvents.Reset();

	for (const FAnimGenControllerAnimNotifyOutput& AnimNotifyOutput : AnimNotifyOutputs)
	{
		if (!AnimNotifyOutput.AnimNotify) { continue; }
		if (AnimNotifyOutput.AutoEncoderAttributeName == NAME_None) { continue; }

		const int32 AttributeIdx = AutoEncoder->FindAttributeIndex(AnimNotifyOutput.AutoEncoderAttributeName);
		if (AttributeIdx == INDEX_NONE)
		{
			Context.LogMessage(EMessageSeverity::Warning, FText::Format(
				LOCTEXT("AttributeAnimNotifyMapAttributeNotFoundWarning", "Cannot create Anim Notify from channel '{0}' - not found in AutoEncoder."),
				FText::FromString(AnimNotifyOutput.AutoEncoderAttributeName.ToString())));
			continue;
		}

		if (AutoEncoder->GetAttributeType(AttributeIdx) != EAnimDatabaseAttributeType::Event)
		{
			Context.LogMessage(EMessageSeverity::Warning, FText::Format(
				LOCTEXT("AttributeAnimNotifyMapAttributeWrongTypeWarning", "Cannot create Anim Notify from channel '{0}' - channel is not Event type."),
				FText::FromString(AnimNotifyOutput.AutoEncoderAttributeName.ToString())));
			continue;
		}

		if (!PoseState.PrevPoseData->AttributeData.GetAttributeActive(0, AttributeIdx) ||
			!PoseState.CurrPoseData->AttributeData.GetAttributeActive(0, AttributeIdx))
		{
			continue;
		}

		bool bPrevTimeUntilEventKnown = false;
		bool bCurrTimeUntilEventKnown = false;
		float PrevTimeUntilEvent = UE_MAX_FLT;
		float CurrTimeUntilEvent = UE_MAX_FLT;
		PoseState.PrevPoseData->AttributeData.GetEvent(bPrevTimeUntilEventKnown, PrevTimeUntilEvent, 0, AttributeIdx);
		PoseState.CurrPoseData->AttributeData.GetEvent(bCurrTimeUntilEventKnown, CurrTimeUntilEvent, 0, AttributeIdx);

		if (bPrevTimeUntilEventKnown &&
			bCurrTimeUntilEventKnown &&
			PrevTimeUntilEvent > AnimNotifyOutput.Apprehension &&
			CurrTimeUntilEvent < AnimNotifyOutput.Apprehension &&
			FMath::Abs(PrevTimeUntilEvent - CurrTimeUntilEvent) < 0.1f)
		{
			FAnimNotifyEvent& NotifyEvent = AnimNotifyEvents.AddDefaulted_GetRef();
			NotifyEvent.Notify = AnimNotifyOutput.AnimNotify;
			NotifyEvent.NotifyName = AnimNotifyOutput.AutoEncoderAttributeName;
		}
	}

	// Write Anim Notify States

	for (const FAnimGenControllerAnimNotifyStateOutput& AnimNotifyStateOutput : AnimNotifyStateOutputs)
	{
		if (!AnimNotifyStateOutput.AnimNotifyState) { continue; }
		if (AnimNotifyStateOutput.AutoEncoderAttributeName == NAME_None) { continue; }

		const int32 AttributeIdx = AutoEncoder->FindAttributeIndex(AnimNotifyStateOutput.AutoEncoderAttributeName);
		if (AttributeIdx == INDEX_NONE)
		{
			Context.LogMessage(EMessageSeverity::Warning, FText::Format(
				LOCTEXT("AttributeAnimNotifyStateMapAttributeNotFoundWarning", "Cannot create Anim Notify State from channel '{0}' - not found in AutoEncoder."),
				FText::FromString(AnimNotifyStateOutput.AutoEncoderAttributeName.ToString())));
			continue;
		}

		const EAnimDatabaseAttributeType Type = AutoEncoder->GetAttributeType(AttributeIdx);

		if (!AnimNotifyStateOutput.bOutputAutoEncoderAttributeActive && Type != EAnimDatabaseAttributeType::Bool && Type != EAnimDatabaseAttributeType::Float)
		{
			Context.LogMessage(EMessageSeverity::Warning, FText::Format(
				LOCTEXT("AttributeAnimNotifyStateMapAttributeWrongTypeWarning", "Cannot create Anim Notify State from channel '{0}' - channel is not Bool or Float type."),
				FText::FromString(AnimNotifyStateOutput.AutoEncoderAttributeName.ToString())));
			continue;
		}

		if (!PoseState.CurrPoseData->AttributeData.GetAttributeActive(0, AttributeIdx))
		{
			continue;
		}

		if (AnimNotifyStateOutput.bOutputAutoEncoderAttributeActive ||
			(Type == EAnimDatabaseAttributeType::Bool && PoseState.CurrPoseData->AttributeData.GetBool(0, AttributeIdx)) ||
			(Type == EAnimDatabaseAttributeType::Float && PoseState.CurrPoseData->AttributeData.GetFloat(0, AttributeIdx) != 0.0f))
		{
			FAnimNotifyEvent& NotifyEvent = AnimNotifyEvents.AddDefaulted_GetRef();
			NotifyEvent.NotifyStateClass = AnimNotifyStateOutput.AnimNotifyState;
			NotifyEvent.NotifyName = AnimNotifyStateOutput.AutoEncoderAttributeName;
		}
	}

	// Add Notifies and States to the AnimInstance

	AnimNotifyEventReferences.Reset();
	const int32 AnimNotifyEventNum = AnimNotifyEvents.Num();
	for (int32 AnimNotifyEventIdx = 0; AnimNotifyEventIdx < AnimNotifyEventNum; AnimNotifyEventIdx++)
	{
		FAnimNotifyEventReference& EventReference = AnimNotifyEventReferences.Emplace_GetRef(&AnimNotifyEvents[AnimNotifyEventIdx], Context.GetAnimInstanceObject());

		FAnimTickRecord TickRecord;
		TickRecord.bActiveContext = true;
		EventReference.GatherTickRecordData(TickRecord);
	}

	Context.AnimInstanceProxy->AddAnimNotifies(AnimNotifyEventReferences, 1.0f);

	// Reset of pose state done

	bPoseStateRequiresReset = false;
}

void FAnimNode_AnimGenController::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(CacheBones_AnyThread);

	FAnimNode_Base::CacheBones_AnyThread(Context);
}

void FAnimNode_AnimGenController::Evaluate_AnyThread(FPoseContext& Output)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Evaluate_AnyThread);

	TRACE_CPUPROFILER_EVENT_SCOPE(FAnimNode_AnimGenController::Evaluate_AnyThread);

	// Output Blank Pose

	Output.ResetToRefPose();

	if (!ActiveController || !PoseState.IsValid() || !bControlsValid) { return; }
	check(ActiveController->IsValid());

	const FBoneContainer& BoneContainer = Output.Pose.GetBoneContainer();
	TArrayView<FTransform> CompactBones = Output.Pose.GetMutableBones();
	const int32 CompactBoneNum = CompactBones.Num();

	// Output Compact Pose

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FAnimNode_AnimGenController::Evaluate_AnyThread::OutputPose);

		for (int32 BoneIdx = 0; BoneIdx < CompactBoneNum; BoneIdx++)
		{
			const int32 PoseBoneIdx = BoneContainer.GetSkeletonPoseIndexFromCompactPoseIndex(FCompactPoseBoneIndex(BoneIdx)).GetInt();
			if (PoseBoneIdx != INDEX_NONE)
			{
				const int32 MeshBoneIdx = BoneContainer.GetMeshPoseIndexFromSkeletonPoseIndex(FSkeletonPoseBoneIndex(PoseBoneIdx)).GetInt();

				if (BoneContainer.GetReferenceSkeleton().IsValidIndex(MeshBoneIdx))
				{
					const int32 AutoEncoderBoneIdx = ActiveController->AutoEncoder->FindBoneIndex(BoneContainer.GetReferenceSkeleton().GetBoneName(MeshBoneIdx));

					if (AutoEncoderBoneIdx != INDEX_NONE)
					{
						CompactBones[BoneIdx] = FTransform(
							((FQuat)PoseState.CurrPoseData->LocalBoneData.BoneRotations[0][AutoEncoderBoneIdx]).GetNormalized(),
							(FVector)PoseState.CurrPoseData->LocalBoneData.BoneLocations[0][AutoEncoderBoneIdx],
							(FVector)PoseState.CurrPoseData->LocalBoneData.BoneScales[0][AutoEncoderBoneIdx]);
					}
				}
			}
		}
	}

	// Output additional bones

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FAnimNode_AnimGenController::Evaluate_AnyThread::OutputBones);

		for (const FAnimGenControllerBoneOutput& BoneOutput : BoneOutputs)
		{
			if (BoneOutput.AutoEncoderAttributeName == NAME_None || BoneOutput.OutputBoneName == NAME_None)
			{
				continue;
			}

			const int32 AttributeIdx = ActiveController->AutoEncoder->FindAttributeIndex(BoneOutput.AutoEncoderAttributeName);

			if (AttributeIdx == INDEX_NONE)
			{
				Output.LogMessage(EMessageSeverity::Warning, FText::Format(
					LOCTEXT("AttributeTransformMapAttributeNotFoundWarning", "Cannot set bone from attribute '{0}' - not found in AutoEncoder."),
					FText::FromString(BoneOutput.AutoEncoderAttributeName.ToString())));
				continue;
			}

			const EAnimDatabaseAttributeType Type = ActiveController->AutoEncoder->GetAttributeType(AttributeIdx);

			if (Type != EAnimDatabaseAttributeType::Transform &&
				Type != EAnimDatabaseAttributeType::Location &&
				Type != EAnimDatabaseAttributeType::Rotation &&
				Type != EAnimDatabaseAttributeType::Scale)
			{
				Output.LogMessage(EMessageSeverity::Warning, FText::Format(
					LOCTEXT("AttributeTransformMapAttributeWrongTypeWarning", "Cannot set bone from attribute '{0}' - attribute is not Transform, Location, Rotation, or Scale type."),
					FText::FromString(BoneOutput.AutoEncoderAttributeName.ToString())));
				continue;
			}

			if (PoseState.CurrPoseData->AttributeData.GetAttributeActive(0, AttributeIdx))
			{
				const int32 PoseBoneIndex = BoneContainer.GetPoseBoneIndexForBoneName(BoneOutput.OutputBoneName);

				if (PoseBoneIndex != INDEX_NONE)
				{
					const FCompactPoseBoneIndex CompactBoneIndex = BoneContainer.GetCompactPoseIndexFromSkeletonPoseIndex(FSkeletonPoseBoneIndex(PoseBoneIndex));

					if (CompactBoneIndex.IsValid() && CompactBoneIndex >= 0 && CompactBoneIndex < CompactBones.Num())
					{
						switch (Type)
						{
						case EAnimDatabaseAttributeType::Transform:
						{
							const FTransform3f BoneTransform = PoseState.CurrPoseData->AttributeData.GetTransform(0, AttributeIdx);

							CompactBones[CompactBoneIndex.GetInt()] = FTransform(
								((FQuat)BoneTransform.GetRotation()).GetNormalized(),
								(FVector)BoneTransform.GetLocation(),
								(FVector)BoneTransform.GetScale3D());
							break;
						}
						case EAnimDatabaseAttributeType::Location:
						{
							CompactBones[CompactBoneIndex.GetInt()].SetLocation((FVector)PoseState.CurrPoseData->AttributeData.GetLocation(0, AttributeIdx));
							break;
						}
						case EAnimDatabaseAttributeType::Rotation:
						{
							CompactBones[CompactBoneIndex.GetInt()].SetRotation(((FQuat)PoseState.CurrPoseData->AttributeData.GetRotation(0, AttributeIdx)).GetNormalized());
							break;
						}
						case EAnimDatabaseAttributeType::Scale:
						{
							CompactBones[CompactBoneIndex.GetInt()].SetScale3D((FVector)PoseState.CurrPoseData->AttributeData.GetScale(0, AttributeIdx));
							break;
						}
						default:
						{
							checkNoEntry();
						}
						}

					}
				}
			}
		}
	}

	// Output Curves

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FAnimNode_AnimGenController::Evaluate_AnyThread::OutputCurves);

		OutputCurves.Reset();

		for (const FAnimGenControllerCurveOutput& CurveOutput : CurveOutputs)
		{
			if (CurveOutput.AutoEncoderAttributeName == NAME_None || CurveOutput.OutputCurveName == NAME_None)
			{
				continue;
			}

			const int32 AttributeIdx = ActiveController->AutoEncoder->FindAttributeIndex(CurveOutput.AutoEncoderAttributeName);

			if (AttributeIdx == INDEX_NONE)
			{
				Output.LogMessage(EMessageSeverity::Warning, FText::Format(
					LOCTEXT("AttributeCurveMapAttributeNotFoundWarning", "Cannot create curve from attribute '{0}' - not found in AutoEncoder."),
					FText::FromString(CurveOutput.AutoEncoderAttributeName.ToString())));
				continue;
			}

			const EAnimDatabaseAttributeType Type = ActiveController->AutoEncoder->GetAttributeType(AttributeIdx);

			if (!CurveOutput.bOutputAutoEncoderAttributeActive &&
				Type != EAnimDatabaseAttributeType::Float &&
				Type != EAnimDatabaseAttributeType::Angle &&
				Type != EAnimDatabaseAttributeType::Bool)
			{
				Output.LogMessage(EMessageSeverity::Warning, FText::Format(
					LOCTEXT("AttributeCurveMapAttributeWrongTypeWarning", "Cannot create curve from attribute '{0}' - attribute is not Float, Angle, or Bool type."),
					FText::FromString(CurveOutput.AutoEncoderAttributeName.ToString())));
				continue;
			}

			if (CurveOutput.bOutputAutoEncoderAttributeActive)
			{
				OutputCurves.Add({ CurveOutput.OutputCurveName, PoseState.CurrPoseData->AttributeData.GetAttributeActive(0, AttributeIdx) ? 1.0f : 0.0f });
			}
			else
			{
				if (PoseState.CurrPoseData->AttributeData.GetAttributeActive(0, AttributeIdx))
				{
					switch (Type)
					{
					case EAnimDatabaseAttributeType::Float: { OutputCurves.Add({ CurveOutput.OutputCurveName, PoseState.CurrPoseData->AttributeData.GetFloat(0, AttributeIdx) }); break; }
					case EAnimDatabaseAttributeType::Bool: { OutputCurves.Add({ CurveOutput.OutputCurveName, PoseState.CurrPoseData->AttributeData.GetBool(0, AttributeIdx) ? 1.0f : 0.0f }); break; }
					case EAnimDatabaseAttributeType::Angle: { OutputCurves.Add({ CurveOutput.OutputCurveName, FMath::RadiansToDegrees(PoseState.CurrPoseData->AttributeData.GetAngle(0, AttributeIdx)) }); break; }
					default: { checkNoEntry(); }
					}
				}
			}
		}

		UE::Anim::FCurveUtils::BuildUnsorted(Output.Curve, OutputCurves);
	}

	// Output Additional Attributes

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FAnimNode_AnimGenController::Evaluate_AnyThread::OutputAttributes);

		for (const FAnimGenControllerAttributeOutput& AttributeOutput : AttributeOutputs)
		{
			if (AttributeOutput.AutoEncoderAttributeName == NAME_None ||
				AttributeOutput.OutputBoneName == NAME_None ||
				AttributeOutput.OutputAttributeName == NAME_None)
			{
				continue;
			}

			const int32 AttributeIdx = ActiveController->AutoEncoder->FindAttributeIndex(AttributeOutput.AutoEncoderAttributeName);

			if (AttributeIdx == INDEX_NONE)
			{
				Output.LogMessage(EMessageSeverity::Warning, FText::Format(
					LOCTEXT("AttributeAttributeMapAttributeNotFoundWarning", "Cannot create attribute from attribute '{0}' - not found in AutoEncoder."),
					FText::FromString(AttributeOutput.AutoEncoderAttributeName.ToString())));
				continue;
			}

			const int32 PoseBoneIndex = BoneContainer.GetPoseBoneIndexForBoneName(AttributeOutput.OutputBoneName);

			if (PoseBoneIndex != INDEX_NONE)
			{
				const FCompactPoseBoneIndex CompactBoneIndex = BoneContainer.GetCompactPoseIndexFromSkeletonPoseIndex(FSkeletonPoseBoneIndex(PoseBoneIndex));

				if (CompactBoneIndex.IsValid() && CompactBoneIndex >= 0 && CompactBoneIndex < CompactBones.Num())
				{
					UE::Anim::FAttributeId AttributeId(AttributeOutput.OutputAttributeName, CompactBoneIndex);

					if (AttributeOutput.bOutputAutoEncoderAttributeActive)
					{
						FIntegerAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FIntegerAnimationAttribute>(AttributeId);
						Attr->Value = PoseState.CurrPoseData->AttributeData.GetAttributeActive(0, AttributeIdx) ? 1 : 0;
						break;
					}
					else if (PoseState.CurrPoseData->AttributeData.GetAttributeActive(0, AttributeIdx))
					{
						const EAnimDatabaseAttributeType Type = ActiveController->AutoEncoder->GetAttributeType(AttributeIdx);

						switch (Type)
						{
						case EAnimDatabaseAttributeType::Null: { break; }
						case EAnimDatabaseAttributeType::Bool:
						{
							FIntegerAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FIntegerAnimationAttribute>(AttributeId);
							Attr->Value = PoseState.CurrPoseData->AttributeData.GetBool(0, AttributeIdx) ? 1 : 0;
							break;
						}
						case EAnimDatabaseAttributeType::Float:
						{
							FFloatAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FFloatAnimationAttribute>(AttributeId);
							Attr->Value = PoseState.CurrPoseData->AttributeData.GetFloat(0, AttributeIdx);
							break;
						}
						case EAnimDatabaseAttributeType::Location:
						{
							FVectorAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FVectorAnimationAttribute>(AttributeId);
							Attr->Value = (FVector)PoseState.CurrPoseData->AttributeData.GetLocation(0, AttributeIdx);
							break;
						}
						case EAnimDatabaseAttributeType::Rotation:
						{
							FQuaternionAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FQuaternionAnimationAttribute>(AttributeId);
							Attr->Value = ((FQuat)PoseState.CurrPoseData->AttributeData.GetRotation(0, AttributeIdx)).GetNormalized();
							break;
						}
						case EAnimDatabaseAttributeType::Scale:
						{
							FVectorAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FVectorAnimationAttribute>(AttributeId);
							Attr->Value = (FVector)PoseState.CurrPoseData->AttributeData.GetScale(0, AttributeIdx);
							break;
						}
						case EAnimDatabaseAttributeType::LinearVelocity:
						{
							FVectorAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FVectorAnimationAttribute>(AttributeId);
							Attr->Value = (FVector)PoseState.CurrPoseData->AttributeData.GetLinearVelocity(0, AttributeIdx);
							break;
						}
						case EAnimDatabaseAttributeType::AngularVelocity:
						{
							FVectorAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FVectorAnimationAttribute>(AttributeId);
							Attr->Value = (FVector)FMath::RadiansToDegrees(PoseState.CurrPoseData->AttributeData.GetAngularVelocity(0, AttributeIdx));
							break;
						}
						case EAnimDatabaseAttributeType::ScalarVelocity:
						{
							FVectorAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FVectorAnimationAttribute>(AttributeId);
							Attr->Value = (FVector)PoseState.CurrPoseData->AttributeData.GetScalarVelocity(0, AttributeIdx);
							break;
						}
						case EAnimDatabaseAttributeType::Direction:
						{
							FVectorAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FVectorAnimationAttribute>(AttributeId);
							Attr->Value = ((FVector)PoseState.CurrPoseData->AttributeData.GetDirection(0, AttributeIdx)).GetSafeNormal();
							break;
						}
						case EAnimDatabaseAttributeType::Transform:
						{
							FTransformAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FTransformAnimationAttribute>(AttributeId);

							const FTransform3f Transform = PoseState.CurrPoseData->AttributeData.GetTransform(0, AttributeIdx);

							Attr->Value = FTransform(
								((FQuat)Transform.GetRotation()).GetNormalized(),
								(FVector)Transform.GetLocation(),
								(FVector)Transform.GetScale3D());

							break;
						}
						case EAnimDatabaseAttributeType::Angle:
						{
							FFloatAnimationAttribute* Attr = Output.CustomAttributes.FindOrAdd<FFloatAnimationAttribute>(AttributeId);
							Attr->Value = FMath::RadiansToDegrees(PoseState.CurrPoseData->AttributeData.GetAngle(0, AttributeIdx));
							break;
						}
						default: {}
						}
					}
				}
			}
		}
	}

	// Write Root Motion Attribute

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FAnimNode_AnimGenController::Evaluate_AnyThread::OutputRootMotion);

		if (RootMotionProvider)
		{
			FVector LocalRootLinearVelocity = (FVector)PoseState.CurrPoseData->RootData.RootRotations[0].UnrotateVector(
				PoseState.CurrPoseData->RootData.RootLinearVelocities[0]);

			FVector LocalRootAngularVelocity = (FVector)PoseState.CurrPoseData->RootData.RootRotations[0].UnrotateVector(
				PoseState.CurrPoseData->RootData.RootAngularVelocities[0]);

			if (bApplyRootVelocityDeadzone)
			{
				if (LocalRootLinearVelocity.SquaredLength() < FMath::Square(RootLinearVelocityDeadzone))
				{
					LocalRootLinearVelocity = FVector::ZeroVector;
				}

				if (LocalRootAngularVelocity.SquaredLength() < FMath::Square(FMath::DegreesToRadians(RootAngularVelocityDeadzone)))
				{
					LocalRootAngularVelocity = FVector::ZeroVector;
				}
			}

			const FTransform RootMotionDelta = FTransform(
				FQuat::MakeFromRotationVector(PoseState.DeltaTime * LocalRootAngularVelocity),
				PoseState.DeltaTime * LocalRootLinearVelocity);

			RootMotionProvider->SetRootMotion(RootMotionDelta, Output.CustomAttributes);
		}
	}
}

#undef LOCTEXT_NAMESPACE