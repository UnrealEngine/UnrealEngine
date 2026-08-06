// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimOps/UAFLoadAnimDatabasePoseAnimOp.h"

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

#include "Animation/AnimRootMotionProvider.h"

#include "AnimDatabasePose.h"

namespace UE::UAF
{
	FUAFLoadAnimDatabasePoseAnimOp::FUAFLoadAnimDatabasePoseAnimOp()
		: FUAFAnimOp(0, 1)
	{
		InitializeAs<FUAFLoadAnimDatabasePoseAnimOp>();
	}

	void FUAFLoadAnimDatabasePoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "DeltaTime", DeltaTime);

		const FUAFAnimOpValueEvaluationContext& AnimOpEvaluationContext = Evaluator.GetActiveEvaluationContext();

		FPoseValueBundleStack ValueBundle(AnimOpEvaluationContext.GetNamedSet());

		// Only build a pose if we have at least one frame of bone data to read from
		if (PoseData && PoseData->GetFrameNum() > 0 && PoseData->GetBoneNum() > 0)
		{
			// Default initialize the bound value maps to the local-space reference pose so that every bone in
			// the named set has a valid value, even those not present in the pose data.
			ValueBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local, /*bIsAdditive*/ false));

			// Output Bone Transforms

			if (TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = ValueBundle.FindBoneTransforms())
			{
				const FAttributeTypedSetPtr& BoneTypedSet = BoneTransforms->GetTypedSet();

				const int32 SetBoneNum = BoneTypedSet->Num();

				for (int32 SetBoneIdx = 0; SetBoneIdx < SetBoneNum; SetBoneIdx++)
				{
					// Create the Attribute Index from the set index
					const FAttributeSetIndex AttributeIdx(SetBoneIdx);

					// Find the matching AnimDatabasePose Bone Index by name
					const int32 LocalBoneIdx = BoneNames.Find(BoneTypedSet->GetName(AttributeIdx));
					if (LocalBoneIdx == INDEX_NONE) { continue; }

					// Find the entry for this AnimDatabasePose Bone index in the provided PoseData
					const int32 RequiredBoneIdx = BoneIndices.Find(LocalBoneIdx);
					if (RequiredBoneIdx == INDEX_NONE) { continue; }

					// Compose the local bone transform from the pose data and write it into the bundle
					const FVector Location = (FVector)PoseData->LocalBoneData.BoneLocations[0][RequiredBoneIdx];
					const FQuat Rotation = ((FQuat)PoseData->LocalBoneData.BoneRotations[0][RequiredBoneIdx]).GetNormalized();
					const FVector Scale = (FVector)PoseData->LocalBoneData.BoneScales[0][RequiredBoneIdx];

					BoneTransforms->SetValue(AttributeIdx, FBoneTransformAnimationAttribute{ FTransform(Rotation, Location, Scale) });
				}
			}

			// Output Root Motion

			if (DeltaTime > UE_SMALL_NUMBER)
			{
				FAttributeNamedSetPtr NamedSet = ValueBundle.GetNamedSet();
				if (NamedSet.IsValid())
				{
					FAttributeTypedSetPtr AttributeTypedSet = NamedSet->FindTypedSet<FTransformAnimationAttribute>();
					if (AttributeTypedSet.IsValid())
					{
						const FAttributeSetIndex SetIndex = AttributeTypedSet->FindIndex(UE::Anim::IAnimRootMotionProvider::AttributeName);
						if (SetIndex.IsValid())
						{
							FAttributeMappingKey MappingKey = FAttributeMappingKey::MakeFromTo<FTransformAnimationAttribute>();
							TBoundValueMap<FTransformAnimationAttribute>* Map = ValueBundle.GetBoundValueMaps().Find<FTransformAnimationAttribute>(MappingKey);

							FVector LocalRootLinearVelocity = (FVector)PoseData->RootData.RootRotations[0].UnrotateVector(
								PoseData->RootData.RootLinearVelocities[0]);

							FVector LocalRootAngularVelocity = (FVector)PoseData->RootData.RootRotations[0].UnrotateVector(
								PoseData->RootData.RootAngularVelocities[0]);

							Map->SetValue(SetIndex, FTransformAnimationAttribute{ FTransform(
								FQuat::MakeFromRotationVector(DeltaTime * LocalRootAngularVelocity),
								DeltaTime * LocalRootLinearVelocity) });
						}
					}
				}
			}
		}

		Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(ValueBundle)));
	}

	void FUAFLoadAnimDatabasePoseAnimOp::SetPoseData(const TSharedPtr<UE::AnimDatabase::FPoseData>& InPoseData, const TArrayView<const FName> InBoneNames, const TArrayView<const int32> InBoneIndices)
	{
		PoseData = InPoseData;
		BoneNames = InBoneNames;
		BoneIndices = InBoneIndices;
	}

	void FUAFLoadAnimDatabasePoseAnimOp::SetDeltaTime(float InDeltaTime)
	{
		DeltaTime = InDeltaTime;
	}
}
