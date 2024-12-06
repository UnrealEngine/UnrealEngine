// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNodes/AnimNode_RetargetPoseFromMesh.h"

#include "IKRigObjectVersion.h"
#include "Animation/AnimCurveUtils.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Retargeter/IKRetargetOps.h"
#include "Retargeter/RetargetOps/CurveRemapOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNode_RetargetPoseFromMesh)


void FAnimNode_RetargetPoseFromMesh::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Initialize_AnyThread)

	FAnimNode_Base::Initialize_AnyThread(Context);

	GetEvaluateGraphExposedInputs().Execute(Context);

	if (RetargetFrom == ERetargetSourceMode::SourcePosePin)
	{
		Source.Initialize(Context);
	}
}

void FAnimNode_RetargetPoseFromMesh::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(CacheBones_AnyThread)

	FAnimNode_Base::CacheBones_AnyThread(Context);

	if (RetargetFrom == ERetargetSourceMode::SourcePosePin)
	{
		Source.CacheBones(Context);
	}

	// rebuild mapping of compact index to full skeleton bone index
	CompactToTargetBoneIndexMap.Reset();
	const TArray<FBoneIndexType>& RequiredBonesArray = Context.AnimInstanceProxy->GetRequiredBones().GetBoneIndicesArray();
	for (FBoneIndexType CompactIndex = 0; CompactIndex < RequiredBonesArray.Num(); ++CompactIndex)
	{
		CompactToTargetBoneIndexMap.Emplace(CompactIndex, RequiredBonesArray[CompactIndex]);
	}
}

void FAnimNode_RetargetPoseFromMesh::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Update_AnyThread)

	FAnimNode_Base::Update_AnyThread(Context);

	// this introduces a frame of latency in setting the pin-driven source component,
    // but we cannot do the work to extract transforms on a worker thread as it is not thread safe.
    GetEvaluateGraphExposedInputs().Execute(Context);

	// delta time stored here and passed to retargeter
	// NOTE: this must be accumulated as Update can be called multiple times
	DeltaTime += Context.GetDeltaTime();

	if (RetargetFrom == ERetargetSourceMode::SourcePosePin)
	{
		// update pose input
		Source.Update(Context);
	}
}

void FAnimNode_RetargetPoseFromMesh::Evaluate_AnyThread(FPoseContext& Output)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Evaluate_AnyThread)
	SCOPE_CYCLE_COUNTER(STAT_IKRetarget);

	auto IsReadyToRun = [this, &Output]()
	{
		if (!IKRetargeterAsset)
		{
			return false; // must have retarget asset
		}

		if (!Processor)
		{
			return false; // must have processor
		}

		const bool bCopyingFromOtherComponent = RetargetFrom != ERetargetSourceMode::SourcePosePin;
		if (bCopyingFromOtherComponent && !SourceMeshComponent.IsValid())
		{
			return false; // if copying from another mesh, must have valid pointer to it
		}

		if (bCopyingFromOtherComponent && PoseToRetargetFromComponentSpace.IsEmpty())
		{
			return false; // if copying from another mesh, pose must be copied already from the PreUpdate()
		}

		if (!bCopyingFromOtherComponent && !Source.GetLinkNode())
		{
			return false; // if copying from input pin, must be connected
		}
		
		// ensure processor was initialized with the currently used assets (source/target meshes and retarget asset)
		// if processor is not ready this tick, it will be next tick as this state will trigger re-initialization
		// NOTE: do in-line reinitialization here once all runtime UObjects are removed (can't right now because UObject creation not allowed off the main thread)
		const USkeletalMesh* TargetMesh = Output.AnimInstanceProxy->GetSkelMeshComponent()->GetSkeletalMeshAsset();
		const USkeletalMesh* SourceMesh = bCopyingFromOtherComponent ? SourceMeshComponent->GetSkeletalMeshAsset() : TargetMesh;
		const bool bIsProcessorReady = Processor->WasInitializedWithTheseAssets(SourceMesh, TargetMesh, IKRetargeterAsset);
		if (!bIsProcessorReady)
		{
			return false;
		}

		if (!IsLODEnabled(Output.AnimInstanceProxy))
		{
			return false; // LOD'd out
		}

		// phew! ready to run
		return true;
	};

	auto FillPoseToRetargetFromInputPin = [this, &Output]()
	{
		// NOTE: in this case, we are copying the input pose from the anim graph pin, so the source and the target skeleton are the same!
		// Retargeting between the same mesh allows retarget operations to modify or reinterpret a pose in some way.
		// But the input pose is local and may be compacted, so we need to reconstruct the full component space pose to pass to the retargeter...

		// start with the full ref pose
		const USkeletalMesh* TargetMesh = Output.AnimInstanceProxy->GetSkelMeshComponent()->GetSkeletalMeshAsset();
		const FReferenceSkeleton& TargetRefSkeleton = TargetMesh->GetRefSkeleton();
		const TArray<FTransform>& TargetLocalRefPose = TargetRefSkeleton.GetRefBonePose();;

		// start with full local ref pose
		InputLocalTransforms.Reset(TargetLocalRefPose.Num());
		InputLocalTransforms = TargetRefSkeleton.GetRefBonePose();
		
		// use the input pose from the anim graph as the pose to retarget from
		if (Source.GetLinkNode())
		{
			// evaluate the input pose
			Source.Evaluate(Output);

			// overwrite required bones with input pose from the anim graph
			for (const TPair<int32, int32>& Pair : CompactToTargetBoneIndexMap)
			{
				const FCompactPoseBoneIndex CompactBoneIndex(Pair.Key);
				if (Output.Pose.IsValidIndex(CompactBoneIndex))
				{
					const int32 TargetBoneIndex = Pair.Value;
					InputLocalTransforms[TargetBoneIndex] = Output.Pose[CompactBoneIndex];
				}
			}
		}
		
		// convert to component space
		FAnimationRuntime::FillUpComponentSpaceTransforms(TargetRefSkeleton, InputLocalTransforms, PoseToRetargetFromComponentSpace);

		// update speed values from the main anim graph curves
		{
			SpeedValuesFromCurves.Reset();
			const TArray<TObjectPtr<URetargetChainSettings>>& ChainSettings = IKRetargeterAsset->GetAllChainSettings();
			for (const TObjectPtr<URetargetChainSettings>& ChainSetting : ChainSettings)
			{
				FName CurveName = ChainSetting->Settings.SpeedPlanting.SpeedCurveName;
				if (CurveName == NAME_None)
				{
					continue;
				}

				// value will be negative if the curve was not found (retargeter ignores negative speeds)
				bool bFoundCurve = false;
				float CurveValue = Output.Curve.Get(CurveName, bFoundCurve, -1.0f);
				SpeedValuesFromCurves.Add(CurveName, CurveValue);
			}
		}
	};
	
	auto ApplyRetargetedPose = [this, &Output](const TArray<FTransform>& RetargetedPose)
	{
		// convert pose to local space and apply to output
		FCSPose<FCompactPose> ComponentPose;
		ComponentPose.InitPose(Output.Pose);
		const FCompactPose& CompactPose = ComponentPose.GetPose();
		for (const TPair<int32, int32>& Pair : CompactToTargetBoneIndexMap)
		{
			const FCompactPoseBoneIndex CompactBoneIndex(Pair.Key);
			if (CompactPose.IsValidIndex(CompactBoneIndex))
			{
				const int32 TargetBoneIndex = Pair.Value;
				ComponentPose.SetComponentSpaceTransform(CompactBoneIndex, RetargetedPose[TargetBoneIndex]);
			}
		}

		// convert to local space
		FCSPose<FCompactPose>::ConvertComponentPosesToLocalPoses(ComponentPose, Output.Pose);

		// once converted back to local space, we copy scale values back
		// (retargeter strips scale values and deals with translation only in component space)
		const TObjectPtr<USkeletalMesh> TargetMesh = Output.AnimInstanceProxy->GetSkelMeshComponent()->GetSkeletalMeshAsset();
		const TArray<FTransform>& RefPose = TargetMesh->GetRefSkeleton().GetRefBonePose();
		for (const TPair<int32, int32>& Pair : CompactToTargetBoneIndexMap)
		{
			const FCompactPoseBoneIndex CompactBoneIndex(Pair.Key);
			if (Output.Pose.IsValidIndex(CompactBoneIndex))
			{
				Output.Pose[CompactBoneIndex].SetScale3D(RefPose[Pair.Value].GetScale3D());
			}
		}
	};

	// remap curves for CurveRemapOp if one is present in the RetargetOp stack
	auto CopyAndRemapCurvesFromSourceToTarget = [this](FBlendedCurve& OutputCurves)
	{
		if (!bCopyCurves)
		{
			return;
		}
	
		if (!(Processor && Processor->IsInitialized()))
		{
			return;
		}

		// copy curves over to same name on target (if it exists)
		OutputCurves.CopyFrom(SourceCurves);
	
		// now remap curves that have different names using the CurveRemapOp data (if there are any)
		FBlendedCurve RemapedCurves;
		const TArray<TObjectPtr<URetargetOpBase>>& RetargetOps = Processor->GetRetargetOps();
		for (URetargetOpBase* RetargetOp : RetargetOps)
		{
			UCurveRemapOp* CurveRemapOp = Cast<UCurveRemapOp>(RetargetOp);
			if (!CurveRemapOp)
			{
				continue;
			}

			if (!CurveRemapOp->bIsEnabled)
			{
				continue;
			}
		
			for (const FCurveRemapPair& CurveToRemap : CurveRemapOp->CurvesToRemap)
			{
				bool bOutIsValid = false;
				const float SourceValue = SourceCurves.Get(CurveToRemap.SourceCurve, bOutIsValid);
				if (bOutIsValid)
				{
					RemapedCurves.Add(CurveToRemap.TargetCurve, SourceValue);
				}
			}
		}
		OutputCurves.Combine(RemapedCurves);
	};

	// check the configuration of the node and output the reference pose unless it's ready to retarget
	if (!IsReadyToRun())
	{
		Output.ResetToRefPose();
		return;
	}

	// if we're retargeting the connected input pose from the anim graph, then evaluate it and get the pose to retarget
	if (RetargetFrom == ERetargetSourceMode::SourcePosePin)
	{
		FillPoseToRetargetFromInputPin(); // (also gets speed curves from anim graph)
	}

	#if WITH_EDITOR
	if (GIsEditor)
	{
		// live preview source asset settings in the retarget, editor only
		// NOTE: this copies goal targets as well, but these are overwritten by IK chain goals
		Processor->CopyIKRigSettingsFromAsset();
	}
	#endif

	// LOD off the IK pass
	bool bForceIKOff = LODThresholdForIK != INDEX_NONE && Output.AnimInstanceProxy->GetLODLevel() > LODThresholdForIK;
	FRetargetProfile RetargetProfileToUse = GetMergedRetargetProfile(bForceIKOff);

	// run the retargeter
	const TArray<FTransform>& RetargetedPose = Processor->RunRetargeter(
		PoseToRetargetFromComponentSpace,
		SpeedValuesFromCurves,
		DeltaTime,
		RetargetProfileToUse);

	// reset delta time (it's accumulated)
	DeltaTime = 0.f;

	// apply the retargeted pose to the output pin
	ApplyRetargetedPose(RetargetedPose);

	// copy and/or remap curves from the source to the target skeletal mesh
	CopyAndRemapCurvesFromSourceToTarget(Output.Curve);
}

void FAnimNode_RetargetPoseFromMesh::PreUpdate(const UAnimInstance* InAnimInstance)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(PreUpdate)

	auto GetPoseToRetargetFromSourceMesh = [this](const USkeletalMeshComponent* TargetMeshComponent)
	{
		// skip if copying from a source pin
		const bool bCopyingFromOtherComponent = RetargetFrom != ERetargetSourceMode::SourcePosePin;
		if (!bCopyingFromOtherComponent)
		{
			return;
		}

		// source mesh not connected or not found
		if (!SourceMeshComponent.IsValid())
		{
			return;
		}

		// if our source is running under leader-pose, then get bone data from there
		USkeletalMeshComponent* ComponentToCopyFrom =  SourceMeshComponent.Get();
		if(USkeletalMeshComponent* LeaderPoseComponent = Cast<USkeletalMeshComponent>(SourceMeshComponent->LeaderPoseComponent.Get()))
		{
			ComponentToCopyFrom = LeaderPoseComponent;
		}
	
		// skip copying pose when component is no longer ticking
		if (!ComponentToCopyFrom->IsRegistered())
		{
			return; 
		}
	
		const bool bUROInSync =
			ComponentToCopyFrom->ShouldUseUpdateRateOptimizations() &&
			ComponentToCopyFrom->AnimUpdateRateParams != nullptr &&
			SourceMeshComponent->AnimUpdateRateParams == TargetMeshComponent->AnimUpdateRateParams;
		const bool bUsingExternalInterpolation = ComponentToCopyFrom->IsUsingExternalInterpolation();
		const TArray<FTransform>& CachedComponentSpaceTransforms = ComponentToCopyFrom->GetCachedComponentSpaceTransforms();
		const bool bArraySizesMatch = CachedComponentSpaceTransforms.Num() == ComponentToCopyFrom->GetComponentSpaceTransforms().Num();

		// copy source array from the appropriate location
		PoseToRetargetFromComponentSpace.Reset();
		if ((bUROInSync || bUsingExternalInterpolation) && bArraySizesMatch)
		{
			// copy from source's cache
			PoseToRetargetFromComponentSpace.Append(CachedComponentSpaceTransforms);
		}
		else
		{
			// copy directly
			PoseToRetargetFromComponentSpace.Append(ComponentToCopyFrom->GetComponentSpaceTransforms());
		}
	
		// strip all scale out of the pose values, the translation of a component-space pose has incorporated scale values
		for (FTransform& Transform : PoseToRetargetFromComponentSpace)
		{
			Transform.SetScale3D(FVector::OneVector);
		}
	};

	auto CopyCurvesFromSourceMesh = [this]()
	{
		if(!bCopyCurves)
		{
			return;
		}

		const UAnimInstance* SourceAnimInstance = SourceMeshComponent->GetAnimInstance();
		if (!SourceAnimInstance)
		{
			return;
		}
		
		// Potential optimization/tradeoff: If we stored the curve results on the mesh component in non-editor scenarios, this would be
		// much faster (but take more memory). As it is, we need to translate the map stored on the anim instance.
		const TMap<FName, float>& AnimCurveList = SourceAnimInstance->GetAnimationCurveList(EAnimCurveType::AttributeCurve);
		SourceCurves.Empty();
		UE::Anim::FCurveUtils::BuildUnsorted(SourceCurves, AnimCurveList);
	};

	auto UpdateSpeedFromSourceMeshCurves = [this]()
	{
		SpeedValuesFromCurves.Reset();

		const UAnimInstance* SourceAnimInstance = SourceMeshComponent->GetAnimInstance();
		if (!SourceAnimInstance)
		{
			return;
		}
		
		const TMap<FName, float>& AnimCurveList = SourceAnimInstance->GetAnimationCurveList(EAnimCurveType::AttributeCurve);
		const TArray<TObjectPtr<URetargetChainSettings>>& ChainSettings = IKRetargeterAsset->GetAllChainSettings();
		for (const TObjectPtr<URetargetChainSettings>& ChainSetting : ChainSettings)
		{
			FName CurveName = ChainSetting->Settings.SpeedPlanting.SpeedCurveName;
			if (CurveName == NAME_None)
			{
				continue;
			}
			
			const float* SourceValue = AnimCurveList.Find(CurveName);
			constexpr float NotFoundValue = -1.0f; // value will be negative if the curve was not found (retargeter ignores negative speeds)
			const float CurveValue = SourceValue ? *SourceValue : NotFoundValue;
			SpeedValuesFromCurves.Add(CurveName, CurveValue);
		}
	};

	// initialization of the retarget processor must be on the main thread
	// NOTE: once UObject creation has been refactored out of IK Rig and IK Retargeter we can do this in-line off the main thread
	USkeletalMeshComponent* TargetMeshComponent = InAnimInstance->GetSkelMeshComponent();
	if (!TryInitializeProcessor(TargetMeshComponent))
	{
		return;
	}

	// copy all the data from the source component
	if (RetargetFrom != ERetargetSourceMode::SourcePosePin)
	{
		GetPoseToRetargetFromSourceMesh(TargetMeshComponent);
		CopyCurvesFromSourceMesh();
		UpdateSpeedFromSourceMeshCurves();
	}
}

void FAnimNode_RetargetPoseFromMesh::CreateRetargetProcessorIfNeeded(UObject* Outer)
{
	if (!Processor && IsInGameThread())
	{
		Processor = NewObject<UIKRetargetProcessor>(Outer);	
	}
}

UIKRetargetProcessor* FAnimNode_RetargetPoseFromMesh::GetRetargetProcessor() const
{
	return Processor;
}

bool FAnimNode_RetargetPoseFromMesh::TryInitializeProcessor(USkeletalMeshComponent* TargetMeshComponent)
{
	if (!ensure(IsInGameThread()))
	{
		// NOTE: remove this when processor no longer needs game thread to initialize
		return false;
	}
	
	if (!Processor)
	{
		Processor = NewObject<UIKRetargetProcessor>(TargetMeshComponent);	
	}
	
	// has user supplied a retargeter asset?
	if (!IKRetargeterAsset)
	{
		return false;
	}
	
	// if user hasn't explicitly connected a source mesh, optionally use the parent mesh component (if there is one)
	if (RetargetFrom == ERetargetSourceMode::ParentSkeletalMeshComponent && !bSearchedForParentComponent)
	{
		bSearchedForParentComponent = true;
		SourceMeshComponent.Reset();
		
		// walk up component hierarchy until we find a skeletal mesh component
		for (USceneComponent* AttachParentComp = TargetMeshComponent->GetAttachParent(); AttachParentComp != nullptr; AttachParentComp = AttachParentComp->GetAttachParent())
		{
			SourceMeshComponent = Cast<USkeletalMeshComponent>(AttachParentComp);
			if (SourceMeshComponent.IsValid())
			{
				break;
			}
		}
	}
	else
	{
		bSearchedForParentComponent = false;
	}
	
	// has a source mesh been plugged in or found?
	const bool bCopyingFromOtherComponent = RetargetFrom != ERetargetSourceMode::SourcePosePin;
	if (bCopyingFromOtherComponent && !SourceMeshComponent.IsValid())
	{
		return false; // can't do anything if we don't have a source mesh component
	}

	// check that both a source and target mesh exist
	const USkeletalMesh* TargetMesh = TargetMeshComponent->GetSkeletalMeshAsset();
	const USkeletalMesh* SourceMesh = bCopyingFromOtherComponent ? SourceMeshComponent->GetSkeletalMeshAsset() : TargetMesh;
	if (!(SourceMesh && TargetMesh))
	{
		return false; // cannot initialize if components are missing skeletal mesh references
	}
	
	// try initializing the processor
	if (!Processor->WasInitializedWithTheseAssets(SourceMesh, TargetMesh, IKRetargeterAsset))
	{
		// initialize retarget processor with source and target skeletal meshes
		// (asset is passed in as outer UObject for new UIKRigProcessor)
		bool bForceIKOff = false;
		FRetargetProfile RetargetProfileToUse = GetMergedRetargetProfile(bForceIKOff);
		Processor->Initialize(SourceMesh, TargetMesh, IKRetargeterAsset, RetargetProfileToUse);
	}

	return Processor->IsInitialized();
}

FRetargetProfile FAnimNode_RetargetPoseFromMesh::GetMergedRetargetProfile(bool bForceIKOff) const
{
	// collect settings to retarget with starting with asset settings and overriding with custom profile
	FRetargetProfile Profile;
	IKRetargeterAsset->FillProfileWithAssetSettings(Profile);
	// load custom profile plugged into the anim node
	Profile.MergeWithOtherProfile(CustomRetargetProfile);
	// force all IK off (skips IK solve)
	if (bForceIKOff)
	{
		Profile.GlobalSettings.bEnableIK = false;
	}

	return Profile;
}

bool FAnimNode_RetargetPoseFromMesh::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FIKRigObjectVersion::GUID);
	// doesn't actually serialize, just write the custom version for PostSerialize
	return false;
}

void FAnimNode_RetargetPoseFromMesh::PostSerialize(const FArchive& Ar)
{
#if WITH_EDITORONLY_DATA
	
	if (Ar.IsLoading())
	{
		if (Ar.CustomVer(FIKRigObjectVersion::GUID) < FIKRigObjectVersion::UseAttachedParentDeprecated)
		{
			RetargetFrom = bUseAttachedParent_DEPRECATED ? ERetargetSourceMode::ParentSkeletalMeshComponent : ERetargetSourceMode::CustomSkeletalMeshComponent;
		}
	}
	
#endif // WITH_EDITORONLY_DATA
}

