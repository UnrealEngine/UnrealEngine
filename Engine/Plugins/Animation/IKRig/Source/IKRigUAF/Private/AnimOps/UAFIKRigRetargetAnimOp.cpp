// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimOps/UAFIKRigRetargetAnimOp.h"

#include "Animation/Skeleton.h"
#include "AnimationRuntime.h"
#include "Engine/SkeletalMesh.h"
#include "ReferencePose.h"
#include "Retargeter/IKRetargeter.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/Attributes/AttributeTypedSet.h"
#include "UAF/Attributes/EngineAttributes.h"

namespace UE::UAF
{
	namespace IKRigRetargetAnimOp::Private
	{
		// Copies values whose names exist on both sides, others keep the destination's values
		template<typename AttributeType>
		void CopyValuesByName(const FPoseValueBundle& InPose, FPoseValueBundle& OutPose)
		{
			const TBoundValueMap<AttributeType>* Input = InPose.GetBoundValueMaps().Find<AttributeType>(FAttributeMappingKey::MakeFromTo<AttributeType>());
			TBoundValueMap<AttributeType>* Output = OutPose.GetBoundValueMaps().Find<AttributeType>(FAttributeMappingKey::MakeFromTo<AttributeType>());
			if (Input == nullptr || Output == nullptr)
			{
				return;
			}

			const FAttributeTypedSet& InputSet = Input->GetTypedSet();
			const FAttributeTypedSet& OutputSet = Output->GetTypedSet();

			const int32 NumValues = FMath::Min(Input->Num(), InputSet.Num());
			for (int32 Index = 0; Index < NumValues; ++Index)
			{
				const FAttributeSetIndex OutputIndex = OutputSet.FindIndex(InputSet.GetName(FAttributeSetIndex(Index)));
				if (OutputIndex.IsValid())
				{
					Output->SetValue(OutputIndex, Input->GetValue(FAttributeSetIndex(Index)));
				}
			}
		}
	}

	FUAFIKRigRetargetAnimOp::FUAFIKRigRetargetAnimOp()
		: FUAFIKRigRetargetAnimOp(nullptr, nullptr)
	{
	}

	FUAFIKRigRetargetAnimOp::FUAFIKRigRetargetAnimOp(const FReferencePose* const* InSourceRefPose, const UIKRetargeter* InRetargeter)
		: FUAFAnimOp(1, 1)
		, SourceRefPosePtr(InSourceRefPose)
		, Retargeter(InRetargeter)
	{
		InitializeAs<FUAFIKRigRetargetAnimOp>();
	}

	bool FUAFIKRigRetargetAnimOp::RefreshJoinCache(
		const USkeletalMesh* InSourceMesh,
		const FReferenceSkeleton& InSourceRefSkeleton,
		const USkeletalMesh* InTargetMesh,
		const FAttributeNamedSet& InSourceNamedSet,
		const FAttributeNamedSet& InTargetNamedSet)
	{
		if (JoinCache.IsBuiltFor(InSourceMesh, InTargetMesh, InSourceNamedSet, InTargetNamedSet))
		{
			return !JoinCache.bBuildFailed;
		}

		const auto StampJoinCache = [this, InSourceMesh, InTargetMesh, &InSourceNamedSet, &InTargetNamedSet](bool bFailed)
		{
			JoinCache.SourceMesh = InSourceMesh;
			JoinCache.TargetMesh = InTargetMesh;
			JoinCache.SourceNamedSet = &InSourceNamedSet;
			JoinCache.TargetNamedSet = &InTargetNamedSet;
			JoinCache.bBuildFailed = bFailed;
		};

		const FAttributeTypedSet* TargetBoneSet = InTargetNamedSet.FindTypedSet<FBoneTransformAnimationAttribute>();
		if (TargetBoneSet == nullptr)
		{
			// No target bones to write, pass the pose through untouched
			StampJoinCache(true);
			return false;
		}

		const FAttributeTypedSet* SourceBoneSet = InSourceNamedSet.FindTypedSet<FBoneTransformAnimationAttribute>();
		const int32 NumSourceBones = SourceBoneSet != nullptr ? SourceBoneSet->Num() : 0;
		if (NumSourceBones == 0)
		{
			// Nothing to read from, pass the pose through untouched
			StampJoinCache(true);
			return false;
		}

		JoinCache.SourceSetToBone.Reset(NumSourceBones);
		JoinCache.SourceSetToBone.AddUninitialized(NumSourceBones);
		bool bAnySourceBoneJoined = false;
		for (int32 SetIndex = 0; SetIndex < NumSourceBones; ++SetIndex)
		{
			const int32 BoneIndex = InSourceRefSkeleton.FindBoneIndex(SourceBoneSet->GetName(FAttributeSetIndex(SetIndex)));
			JoinCache.SourceSetToBone[SetIndex] = BoneIndex;
			bAnySourceBoneJoined |= BoneIndex != INDEX_NONE;
		}

		if (!bAnySourceBoneJoined)
		{
			// Disjoint skeletons, retargeting the bind pose would destroy the incoming pose
			StampJoinCache(true);
			return false;
		}

		const FReferenceSkeleton& TargetRefSkeleton = InTargetMesh->GetRefSkeleton();
		const int32 NumTargetBones = TargetBoneSet->Num();
		JoinCache.TargetSetToBone.Reset(NumTargetBones);
		JoinCache.TargetSetToBone.AddUninitialized(NumTargetBones);
		JoinCache.TargetSetParentToBone.Reset(NumTargetBones);
		JoinCache.TargetSetParentToBone.AddUninitialized(NumTargetBones);
		for (int32 SetIndex = 0; SetIndex < NumTargetBones; ++SetIndex)
		{
			const FAttributeSetIndex BoneSetIndex(SetIndex);
			JoinCache.TargetSetToBone[SetIndex] = TargetRefSkeleton.FindBoneIndex(TargetBoneSet->GetName(BoneSetIndex));

			const FAttributeSetIndex ParentSetIndex = TargetBoneSet->GetParentIndex(BoneSetIndex);
			if (ParentSetIndex.IsValid())
			{
				const int32 ParentBoneIndex = TargetRefSkeleton.FindBoneIndex(TargetBoneSet->GetName(ParentSetIndex));
				if (ParentBoneIndex == INDEX_NONE)
				{
					// No parent global to form a local from, skip the bone and keep the input's value
					JoinCache.TargetSetToBone[SetIndex] = INDEX_NONE;
				}
				JoinCache.TargetSetParentToBone[SetIndex] = ParentBoneIndex;
			}
			else
			{
				JoinCache.TargetSetParentToBone[SetIndex] = INDEX_NONE;
			}
		}

		StampJoinCache(false);
		return true;
	}

	void FUAFIKRigRetargetAnimOp::GatherSourcePose(const FReferenceSkeleton& InSourceRefSkeleton, const FPoseValueBundle& InInputPose)
	{
		// Value bundles are skeleton-local transforms, scattered by name onto the bind pose so undriven bones stay at the bind pose.
		SourceLocalPose = InSourceRefSkeleton.GetRefBonePose();

		if (const TBoundValueMap<FBoneTransformAnimationAttribute>* SourceBones = InInputPose.FindBoneTransforms())
		{
			const int32 NumJoinedBones = FMath::Min(SourceBones->Num(), JoinCache.SourceSetToBone.Num());
			for (int32 SetIndex = 0; SetIndex < NumJoinedBones; ++SetIndex)
			{
				const int32 BoneIndex = JoinCache.SourceSetToBone[SetIndex];
				if (SourceLocalPose.IsValidIndex(BoneIndex))
				{
					SourceLocalPose[BoneIndex] = SourceBones->GetValue(FAttributeSetIndex(SetIndex)).Value;
				}
			}
		}

		// The processor works on component space poses, this reuses the scratch array's capacity
		FAnimationRuntime::FillUpComponentSpaceTransforms(InSourceRefSkeleton, SourceLocalPose, SourceGlobalPose);
	}

	void FUAFIKRigRetargetAnimOp::WriteRetargetedPose(const TArray<FTransform>& InTargetGlobalPose, FPoseValueBundle& OutPose) const
	{
		TBoundValueMap<FBoneTransformAnimationAttribute>* OutputBones = OutPose.FindBoneTransforms();
		if (OutputBones == nullptr)
		{
			return;
		}

		const int32 NumJoinedBones = FMath::Min(OutputBones->Num(), JoinCache.TargetSetToBone.Num());
		for (int32 SetIndex = 0; SetIndex < NumJoinedBones; ++SetIndex)
		{
			const int32 BoneIndex = JoinCache.TargetSetToBone[SetIndex];
			if (!InTargetGlobalPose.IsValidIndex(BoneIndex))
			{
				continue;
			}

			// Bones without a set parent store model space.
			const int32 ParentBoneIndex = JoinCache.TargetSetParentToBone[SetIndex];
			const FTransform NewLocal = InTargetGlobalPose.IsValidIndex(ParentBoneIndex)
				? InTargetGlobalPose[BoneIndex] * InTargetGlobalPose[ParentBoneIndex].Inverse()
				: InTargetGlobalPose[BoneIndex];

			OutputBones->SetValue(FAttributeSetIndex(SetIndex), FBoneTransformAnimationAttribute{ NewLocal });
		}
	}

	void FUAFIKRigRetargetAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		SCOPED_NAMED_EVENT(AnimOp_IKRigRetarget, FColor::Purple);

		FPoseValueBundleCoWRef* InputRef = Evaluator.GetEvaluationStack().PeekMutable();

		// Empty or additive bundles pass through unretargeted, an additive delta is not a pose the IK retargeter can work on.
		if (InputRef == nullptr || InputRef->Get().IsEmpty() || InputRef->Get().IsAdditive())
		{
			return;
		}

		const FPoseValueBundle& InputPose = InputRef->Get();
		const FAttributeNamedSet& InputNamedSet = InputPose.GetNamedSet();

		// The retargeter consumes local-space bones, anything else passes through untouched
		const FValueSpace InputSpace = InputPose.GetValueSpace();
		const bool bIsLocalSpace = InputSpace.GetType() == EValueSpaceType::Local
			|| (InputSpace.GetType() == EValueSpaceType::Mixed && InputSpace.GetMixedSpaceFlags() == EMixedSpaceFlags::None);
		if (!bIsLocalSpace)
		{
			return;
		}

		// Source topology: the mesh from the node's refreshed ref pose
		const FReferencePose* SourceRefPose = SourceRefPosePtr != nullptr ? *SourceRefPosePtr : nullptr;
		const USkeletalMesh* SourceMesh = SourceRefPose != nullptr ? SourceRefPose->SkeletalMesh.Get() : nullptr;
		const FReferenceSkeleton* SourceRefSkeleton = SourceMesh != nullptr ? &SourceMesh->GetRefSkeleton() : nullptr;

		const FUAFAnimOpValueEvaluationContext& Context = Evaluator.GetActiveEvaluationContext();
		const USkeletalMesh* TargetMesh = Context.GetSkeletalMesh();
		const FAttributeNamedSet& TargetNamedSet = Context.GetNamedSet();

		if (SourceRefSkeleton == nullptr || TargetMesh == nullptr || Retargeter == nullptr)
		{
			return;
		}

		// A pairing that already failed initialization is not retried until it changes
		if (FailedInitSourceMesh.Get() == SourceMesh && FailedInitTargetMesh.Get() == TargetMesh
			&& FailedInitRetargeter.Get() == Retargeter.Get() && FailedInitRetargeterVersion == Retargeter->GetVersion())
		{
			return;
		}

		// Rebuild the processor only when the pairing changes. This runs on the evaluation thread,
		// so the first frame of a new pairing pays for the whole initialization.
		if (!Processor.WasInitializedWithTheseAssets(SourceMesh, TargetMesh, Retargeter.Get()))
		{
			Profile.FillProfileWithAssetSettings(Retargeter.Get());

			FRetargetInitParameters InitParams;
			InitParams.SourceSkeletalMesh = SourceMesh;
			InitParams.TargetSkeletalMesh = TargetMesh;
			InitParams.RetargeterAsset = Retargeter.Get();
			InitParams.CustomProfile = &Profile;
			InitParams.bSuppressWarnings = false;
			Processor.Initialize(InitParams);

			if (!Processor.IsInitialized())
			{
				FailedInitSourceMesh = SourceMesh;
				FailedInitTargetMesh = TargetMesh;
				FailedInitRetargeter = Retargeter.Get();
				FailedInitRetargeterVersion = Retargeter->GetVersion();
			}
		}

		if (!Processor.IsInitialized() || !RefreshJoinCache(SourceMesh, *SourceRefSkeleton, TargetMesh, InputNamedSet, TargetNamedSet))
		{
			return;
		}

		// Bound curve values for the processor's override/curve consumers
		InputCurveValues.Reset();
		if (const TBoundValueMap<FFloatAnimationAttribute>* InputCurves = InputPose.FindFloatCurves())
		{
			const FAttributeTypedSet& CurveSet = InputCurves->GetTypedSet();
			const int32 NumCurves = FMath::Min(InputCurves->Num(), CurveSet.Num());
			for (int32 CurveIndex = 0; CurveIndex < NumCurves; ++CurveIndex)
			{
				const FAttributeSetIndex SetIndex(CurveIndex);
				InputCurveValues.Add(CurveSet.GetName(SetIndex), InputCurves->GetValue(SetIndex).Value);
			}
		}

		GatherSourcePose(*SourceRefSkeleton, InputPose);

		FRetargetRunParameters RunParams;
		RunParams.SourceGlobalPose = &SourceGlobalPose;
		RunParams.Profile = &Profile;
		RunParams.OverrideSetsToApply = Retargeter->GetOverrideSetsToApply();
		RunParams.BoundCurveValues = &InputCurveValues;
		RunParams.DeltaTime = 0.0f;
		RunParams.LOD = Evaluator.GetCurrentLOD();
		const TArray<FTransform>& TargetGlobalPose = Processor.RunRetargeter(RunParams);

		// Overwrite in place when the input already uses the target set: curves, attributes and
		// unjoined bones pass straight through, and no output bundle is built unless the input
		// is borrowed and has to be cloned first
		if (&InputNamedSet == &TargetNamedSet)
		{
			// Only write into memory we own. Clone a borrowed pose first.
			if (!InputRef->IsUnique())
			{
				*InputRef = FPoseValueBundleCoWRef::MakeCopy(*InputRef);
			}
			WriteRetargetedPose(TargetGlobalPose, InputRef->GetMutable());
			return;
		}

		// A foreign named set goes through a fresh bundle in the target set: set defaults first,
		// then input values by name, then the retargeted bones
		FPoseValueBundleStack OutputBundle(TargetNamedSet);
		OutputBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));
		FPoseValueBundle& OutputPose = FPoseValueBundle::From(OutputBundle);

		using namespace IKRigRetargetAnimOp::Private;
		CopyValuesByName<FBoneTransformAnimationAttribute>(InputPose, OutputPose);
		CopyValuesByName<FFloatAnimationAttribute>(InputPose, OutputPose);
		CopyValuesByName<FTransformAnimationAttribute>(InputPose, OutputPose);
		CopyValuesByName<FIntegerAnimationAttribute>(InputPose, OutputPose);
		CopyValuesByName<FVectorAnimationAttribute>(InputPose, OutputPose);
		CopyValuesByName<FQuaternionAnimationAttribute>(InputPose, OutputPose);
		WriteRetargetedPose(TargetGlobalPose, OutputPose);

		*InputRef = FPoseValueBundleCoWRef::MakeFrom(MoveTemp(OutputBundle));
	}

	TUniquePtr<FUAFAnimOp> FUAFIKRigRetargetMethodDesc::CreateOp(const FReferencePose* const* InSourceRefPose) const
	{
		// CreateOp runs on the game thread, resolve the asset here so the op never loads on an
		// evaluation thread. Returns null — and therefore plain remapping — when the asset is
		// unset, fails to load, or is not an IK Retargeter.
		const UIKRetargeter* ResolvedRetargeter = IKRetargeter.IsNull() ? nullptr : Cast<UIKRetargeter>(IKRetargeter.LoadSynchronous());
		if (ResolvedRetargeter == nullptr)
		{
			return nullptr;
		}

		return MakeUnique<FUAFIKRigRetargetAnimOp>(InSourceRefPose, ResolvedRetargeter);
	}
} // namespace UE::UAF
