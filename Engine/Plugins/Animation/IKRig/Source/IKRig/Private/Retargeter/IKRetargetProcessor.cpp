// Copyright Epic Games, Inc. All Rights Reserved.

#include "Retargeter/IKRetargetProcessor.h"

#include "IKRigLogger.h"
#include "Rig/IKRigDefinition.h"

#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetProfile.h"
#include "Retargeter/IKRetargetOps.h"
#include "Retargeter/RetargetOps/PelvisMotionOp.h"

#include "Engine/SkeletalMesh.h"
#include "Retargeter/RetargetOps/CopyBasePoseOp.h"
#include "Retargeter/RetargetOps/ScaleSourceOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(IKRetargetProcessor)

#define LOCTEXT_NAMESPACE "IKRetargetProcessor"

// This is the default end of branch index value, meaning we haven't cached it yet
#define RETARGETSKELETON_INVALID_BRANCH_INDEX -2

void FRetargetSkeleton::Initialize(
	const USkeletalMesh* InSkeletalMesh,
	const TArray<FBoneChain>& BoneChains,
	const FName InRetargetPoseName,
	const FIKRetargetPose* RetargetPose,
	const FName RetargetRootBone,
	const double ScaleFactor)
{
	// reset all skeleton data
	Reset();
	
	// record which skeletal mesh this is running on
	SkeletalMesh = InSkeletalMesh;
	
	// copy names and parent indices into local storage
	const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
	for (int32 BoneIndex=0; BoneIndex<RefSkeleton.GetNum(); ++BoneIndex)
	{
		BoneNames.Add(RefSkeleton.GetBoneName(BoneIndex));
		ParentIndices.Add(RefSkeleton.GetParentIndex(BoneIndex));	
	}

	// initialize branch caching
	CachedEndOfBranchIndices.Init(RETARGETSKELETON_INVALID_BRANCH_INDEX, ParentIndices.Num());

	// update retarget pose to reflect custom offsets (applies stored offsets)
	// NOTE: this must be done AFTER generating IsBoneInAnyTargetChain array above
	GenerateRetargetPose(InRetargetPoseName, RetargetPose, RetargetRootBone, ScaleFactor);
}

void FRetargetSkeleton::FillPerBoneChainNames(const TArray<FResolvedBoneChain>& InBoneChains)
{
	// record array of FName per-bone specifying which chain each bone belongs to

	// set all to NAME_None by default
	ChainThatContainsBone.Init(NAME_None, BoneNames.Num());

	// spin through all bones on all the resolved chains on this skeleton
	for (const FResolvedBoneChain& BoneChain : InBoneChains)
	{
		for (const int32 BoneIndex : BoneChain.BoneIndices)
		{
			ChainThatContainsBone[BoneIndex] = BoneChain.ChainName;
		}
	}
}

void FRetargetSkeleton::Reset()
{
	BoneNames.Reset();
	ParentIndices.Reset();
	RetargetLocalPose.Reset();
	RetargetGlobalPose.Reset();
	SkeletalMesh = nullptr;
}

void FRetargetSkeleton::GenerateRetargetPose(
	const FName InRetargetPoseName,
	const FIKRetargetPose* InRetargetPose,
	const FName RetargetRootBone,
	const double ScaleFactor)
{
	// record the name of the retarget pose (prevents re-initialization if profile swaps it)
	RetargetPoseName = InRetargetPoseName;
	RetargetPoseVersion = InRetargetPose->GetVersion();
	RetargetPoseScale = ScaleFactor;
	
	// initialize retarget pose to the skeletal mesh reference pose
	RetargetLocalPose = SkeletalMesh->GetRefSkeleton().GetRefBonePose();
	// copy local pose to global
	RetargetGlobalPose = RetargetLocalPose;
	// convert to global space
	UpdateGlobalTransformsBelowBone(INDEX_NONE, RetargetLocalPose, RetargetGlobalPose);

	// strip scale (done AFTER generating global pose so that scales are baked into translation)
	for (int32 BoneIndex=0; BoneIndex<BoneNames.Num(); ++BoneIndex)
	{
		RetargetLocalPose[BoneIndex].SetScale3D(FVector::OneVector);
		RetargetGlobalPose[BoneIndex].SetScale3D(FVector::OneVector);
	}

	// no retarget pose specified (will use default pose from skeletal mesh with no offsets)
	if (RetargetRootBone == NAME_None)
	{
		return;
	}
	
	// apply root translation offset
	const int32 RootBoneIndex = FindBoneIndexByName(RetargetRootBone);
	if (RootBoneIndex != INDEX_NONE)
	{
		FTransform& RootTransform = RetargetGlobalPose[RootBoneIndex];
		RootTransform.AddToTranslation(InRetargetPose->GetRootTranslationDelta());
		UpdateLocalTransformOfSingleBone(RootBoneIndex, RetargetLocalPose, RetargetGlobalPose);
	}

	// apply retarget pose offsets (retarget pose is stored as offset relative to reference pose)
	const TArray<FTransform>& RefPoseLocal = SkeletalMesh->GetRefSkeleton().GetRefBonePose();
	for (const TTuple<FName, FQuat>& BoneDelta : InRetargetPose->GetAllDeltaRotations())
	{
		const int32 BoneIndex = FindBoneIndexByName(BoneDelta.Key);
		if (BoneIndex == INDEX_NONE)
		{
			// this can happen if a retarget pose recorded a bone offset for a bone that is not present in the
			// target skeleton; ie, the retarget pose was generated from a different Skeletal Mesh with extra bones
			continue;
		}

		const FQuat LocalBoneRotation = RefPoseLocal[BoneIndex].GetRotation() * BoneDelta.Value;
		RetargetLocalPose[BoneIndex].SetRotation(LocalBoneRotation);
	}

	// update global transforms based on local pose modified by the retarget pose offsets
	UpdateGlobalTransformsBelowBone(INDEX_NONE, RetargetLocalPose, RetargetGlobalPose);

	// scale the retarget pose
	if (!FMath::IsNearlyEqual(ScaleFactor, 1.0f))
	{
		// scale translations of global transforms
		for (FTransform& BoneTransform : RetargetGlobalPose)
		{
			BoneTransform.SetTranslation(BoneTransform.GetTranslation() * ScaleFactor);
		}

		// update the local transforms
		UpdateLocalTransformsBelowBone(INDEX_NONE, RetargetLocalPose, RetargetGlobalPose);
	}
}

int32 FRetargetSkeleton::FindBoneIndexByName(const FName InName) const
{
	return BoneNames.IndexOfByPredicate([&InName](const FName BoneName)
	{
		return BoneName == InName;
	});
}

void FRetargetSkeleton::UpdateGlobalTransformsBelowBone(
	const int32 StartBoneIndex,
	const TArray<FTransform>& InLocalPose,
	TArray<FTransform>& OutGlobalPose) const
{
	check(BoneNames.IsValidIndex(StartBoneIndex+1));
	check(BoneNames.Num() == InLocalPose.Num());
	check(BoneNames.Num() == OutGlobalPose.Num());
	
	for (int32 BoneIndex=StartBoneIndex+1; BoneIndex<OutGlobalPose.Num(); ++BoneIndex)
	{
		UpdateGlobalTransformOfSingleBone(BoneIndex,InLocalPose,OutGlobalPose);
	}
}

void FRetargetSkeleton::SetGlobalTransformAndUpdateChildren(const int32 InBoneToSetIndex, const FTransform& InNewTransform, TArray<FTransform>& InOutGlobalPose) const
{
	check(BoneNames.Num() == InOutGlobalPose.Num());
	check(InOutGlobalPose.IsValidIndex(InBoneToSetIndex));

	const FTransform PrevTransform = InOutGlobalPose[InBoneToSetIndex];
	InOutGlobalPose[InBoneToSetIndex] = InNewTransform;

	TArray<int32> ChildBoneIndices;
	GetChildrenIndicesRecursive(InBoneToSetIndex, ChildBoneIndices);
	for (const int32 ChildBoneIndex : ChildBoneIndices)
	{
		const FTransform RelativeToPrev = InOutGlobalPose[ChildBoneIndex].GetRelativeTransform(PrevTransform);
		InOutGlobalPose[ChildBoneIndex] = RelativeToPrev * InNewTransform;
	}
}

void FRetargetSkeleton::UpdateLocalTransformsBelowBone(
	const int32 StartBoneIndex,
	TArray<FTransform>& OutLocalPose,
	const TArray<FTransform>& InGlobalPose) const
{
	check(BoneNames.IsValidIndex(StartBoneIndex+1));
	check(BoneNames.Num() == OutLocalPose.Num());
	check(BoneNames.Num() == InGlobalPose.Num());
	
	for (int32 BoneIndex=StartBoneIndex+1; BoneIndex<InGlobalPose.Num(); ++BoneIndex)
	{
		UpdateLocalTransformOfSingleBone(BoneIndex, OutLocalPose, InGlobalPose);
	}
}

void FRetargetSkeleton::UpdateGlobalTransformOfSingleBone(
	const int32 BoneIndex,
	const TArray<FTransform>& InLocalPose,
	TArray<FTransform>& OutGlobalPose) const
{
	const int32 ParentIndex = ParentIndices[BoneIndex];
	if (ParentIndex == INDEX_NONE)
	{
		// root always in global space already, no conversion required
		OutGlobalPose[BoneIndex] = InLocalPose[BoneIndex];
		return; 
	}
	const FTransform& ChildLocalTransform = InLocalPose[BoneIndex];
	const FTransform& ParentGlobalTransform = OutGlobalPose[ParentIndex];
	OutGlobalPose[BoneIndex] = ChildLocalTransform * ParentGlobalTransform;
}

void FRetargetSkeleton::UpdateLocalTransformOfSingleBone(
	const int32 BoneIndex,
	TArray<FTransform>& OutLocalPose,
	const TArray<FTransform>& InGlobalPose) const
{
	const int32 ParentIndex = ParentIndices[BoneIndex];
	if (ParentIndex == INDEX_NONE)
	{
		// root bone, so just set the local pose to the global pose
		OutLocalPose[BoneIndex] = InGlobalPose[BoneIndex];
		return;
	}
	const FTransform& ChildGlobalTransform = InGlobalPose[BoneIndex];
	const FTransform& ParentGlobalTransform = InGlobalPose[ParentIndex];
	OutLocalPose[BoneIndex] = ChildGlobalTransform.GetRelativeTransform(ParentGlobalTransform);
}

FTransform FRetargetSkeleton::GetGlobalRetargetPoseOfSingleBone(
	const int32 BoneIndex,
	const TArray<FTransform>& InGlobalPose) const
{
	const int32 ParentIndex = ParentIndices[BoneIndex];
	if (ParentIndex == INDEX_NONE)
	{
		return RetargetLocalPose[BoneIndex]; // root always in global space
	}
	const FTransform& ChildLocalTransform = RetargetLocalPose[BoneIndex];
	const FTransform& ParentGlobalTransform = InGlobalPose[ParentIndex];
	return ChildLocalTransform * ParentGlobalTransform;
}

int32 FRetargetSkeleton::GetCachedEndOfBranchIndex(const int32 InBoneIndex) const
{
	if (!CachedEndOfBranchIndices.IsValidIndex(InBoneIndex))
	{
		return INDEX_NONE;
	}

	// already cached
	if (CachedEndOfBranchIndices[InBoneIndex] != RETARGETSKELETON_INVALID_BRANCH_INDEX)
	{
		return CachedEndOfBranchIndices[InBoneIndex];
	}

	const int32 NumBones = BoneNames.Num();
	
	// if we're asking for the first or last bone, return the last bone  
	if (InBoneIndex == 0 || InBoneIndex + 1 >= NumBones)
	{
		CachedEndOfBranchIndices[InBoneIndex] = NumBones-1;
		return CachedEndOfBranchIndices[InBoneIndex];
	}

	CachedEndOfBranchIndices[InBoneIndex] = INDEX_NONE;
	const int32 StartParentIndex = GetParentIndex(InBoneIndex);
	int32 BoneIndex = InBoneIndex + 1;
	int32 ParentIndex = GetParentIndex(BoneIndex);

	// if next child bone's parent is less than or equal to StartParentIndex,
	// we are leaving the branch so no need to go further
	int32 BoneIndexAtEndOfBranch = RETARGETSKELETON_INVALID_BRANCH_INDEX;
	while (ParentIndex > StartParentIndex)
	{
		BoneIndexAtEndOfBranch = BoneIndex;
		BoneIndex++;
		if (BoneIndex >= NumBones)
		{
			break;
		}
		ParentIndex = GetParentIndex(BoneIndex);
	}

	// set once (outside of while loop above) to avoid potential race condition
	CachedEndOfBranchIndices[InBoneIndex] = BoneIndexAtEndOfBranch;

	return CachedEndOfBranchIndices[InBoneIndex];
}

void FRetargetSkeleton::GetChildrenIndices(const int32 BoneIndex, TArray<int32>& OutChildren) const
{
	const int32 LastBranchIndex = GetCachedEndOfBranchIndex(BoneIndex);
	if (LastBranchIndex == INDEX_NONE)
	{
		// no children (leaf bone)
		return;
	}
	
	for (int32 ChildBoneIndex = BoneIndex + 1; ChildBoneIndex <= LastBranchIndex; ChildBoneIndex++)
	{
		if (GetParentIndex(ChildBoneIndex) == BoneIndex)
		{
			OutChildren.Add(ChildBoneIndex);
		}
	}
}

void FRetargetSkeleton::GetChildrenIndicesRecursive(const int32 BoneIndex, TArray<int32>& OutChildren) const
{
	const int32 LastBranchIndex = GetCachedEndOfBranchIndex(BoneIndex);
	if (LastBranchIndex == INDEX_NONE)
	{
		// no children (leaf bone)
		return;
	}
	
	for (int32 ChildBoneIndex = BoneIndex + 1; ChildBoneIndex <= LastBranchIndex; ChildBoneIndex++)
	{
		OutChildren.Add(ChildBoneIndex);
	}
}

bool FRetargetSkeleton::IsParentOf(const int32 PotentialParentIndex, const int32 ChildBoneIndex) const
{
	int32 ParentIndex = GetParentIndex(ChildBoneIndex);
	while (ParentIndex != INDEX_NONE)
	{
		if (ParentIndex == PotentialParentIndex)
		{
			return true;
		}
		
		ParentIndex = GetParentIndex(ParentIndex);
	}
	
	return false;
}

int32 FRetargetSkeleton::GetParentIndex(const int32 BoneIndex) const
{
	if (BoneIndex < 0 || BoneIndex>=ParentIndices.Num() || BoneIndex == INDEX_NONE)
	{
		return INDEX_NONE;
	}

	return ParentIndices[BoneIndex];
}

void FTargetSkeleton::Initialize(
	const USkeletalMesh* InSkeletalMesh,
	const TArray<FBoneChain>& BoneChains,
	const FName InRetargetPoseName,
	const FIKRetargetPose* RetargetPose,
	const FName RetargetRootBone)
{
	Reset();

	constexpr double TargetSkeletonScaleFactor = 1.0;
	FRetargetSkeleton::Initialize(InSkeletalMesh, BoneChains, InRetargetPoseName, RetargetPose, RetargetRootBone, TargetSkeletonScaleFactor);

	// make storage for per-bone "Is Retargeted" flag (used for hierarchy updates)
	// these are bones that are in a target chain that is mapped to a source chain (ie, will actually be retargeted)
	// these flags are actually set later between Op::Initialize() and Op::PostInitialize()
	bIsMaskInitialized = false;
	IsBoneRetargeted.Init(false, BoneNames.Num());

	// initialize pose for base local pose (may be overridden by pose copier, but uses retarget pose by default)
	InputLocalPose = RetargetLocalPose;
	
	// initialize storage for output pose (the result of the retargeting)
	OutputGlobalPose = RetargetGlobalPose;
}

void FTargetSkeleton::Reset()
{
	FRetargetSkeleton::Reset();
	OutputGlobalPose.Reset();
}

void FTargetSkeleton::UpdateGlobalTransformsWithMask(
	const TArray<bool>& InBoneMask,
	const TArray<FTransform>& InLocalPose,
	TArray<FTransform>& InOutGlobalPose) const
{
	check(InBoneMask.Num() == InOutGlobalPose.Num());
	
	for (int32 BoneIndex=0; BoneIndex<InOutGlobalPose.Num(); ++BoneIndex)
	{
		if (!InBoneMask[BoneIndex])
		{
			UpdateGlobalTransformOfSingleBone(BoneIndex, InLocalPose, InOutGlobalPose);
		}
	}
}

void FTargetSkeleton::SetRetargetedBones(const TSet<int32>& InRetargetedBones)
{
	IsBoneRetargeted.Init(false, BoneNames.Num());
	for (int32 BoneIndex : InRetargetedBones)
	{
		IsBoneRetargeted[BoneIndex] = true;
	}
	bIsMaskInitialized = true;
}

bool FTargetSkeleton::GetIsBoneRetargeted(int32 InBoneIndex) const
{
	if (!ensure(bIsMaskInitialized))
	{
		return false;
	}
	
	return IsBoneRetargeted[InBoneIndex];
}

const TArray<bool>& FTargetSkeleton::GetRetargetedBonesMask() const
{
	return IsBoneRetargeted;
}

FResolvedBoneChain::FResolvedBoneChain(
	const FBoneChain& InBoneChain,
	const FRetargetSkeleton& InSkeleton,
	FIKRigLogger& InLog)
{
	// store the bone chain data
	ChainName = InBoneChain.ChainName;
	StartBone = InBoneChain.StartBone.BoneName;
	EndBone = InBoneChain.EndBone.BoneName;
	IKGoalName = InBoneChain.IKGoalName;
	
	// validate start and end bones exist and are not the root
	const int32 StartIndex = InSkeleton.FindBoneIndexByName(StartBone);
	const int32 EndIndex = InSkeleton.FindBoneIndexByName(EndBone);
	bFoundStartBone = StartIndex > INDEX_NONE;
	bFoundEndBone = EndIndex > INDEX_NONE;

	// no need to build the chain if start/end indices are wrong 
	const bool bIsWellFormed = bFoundStartBone && bFoundEndBone && EndIndex >= StartIndex;
	if (!bIsWellFormed)
	{
		return;
	}
	
	// init array with end bone 
	BoneIndices = {EndIndex};

	// record all bones in chain while walking up the hierarchy (tip to root of chain)
	int32 ParentIndex = InSkeleton.GetParentIndex(EndIndex);
	while (ParentIndex > INDEX_NONE && ParentIndex >= StartIndex)
	{
		BoneIndices.Add(ParentIndex);
		ParentIndex = InSkeleton.GetParentIndex(ParentIndex);
	}

	// did we walk all the way up without finding the start bone?
	if (BoneIndices.Last() != StartIndex)
	{
		BoneIndices.Reset();
		return;
	}
	
	// confirm that end bone is child of start bone
	bEndIsStartOrChildOfStart = true;
	
	// reverse the indices (we want root to tip order)
	Algo::Reverse(BoneIndices);

	// update the ref pose stored in the chain
	UpdatePoseFromSkeleton(InSkeleton);
	
	// calculate parameter of each bone, normalized by the length of the bone chain
	CalculateBoneParameters(InLog);
}

bool FResolvedBoneChain::IsValid() const
{
	return bFoundStartBone && bFoundEndBone && bEndIsStartOrChildOfStart;
}

void FResolvedBoneChain::UpdatePoseFromSkeleton(const FRetargetSkeleton& InSkeleton)
{
	// store all the initial bone transforms in the bone chain
	RefPoseGlobalTransforms.Reset();
	for (int32 Index=0; Index < BoneIndices.Num(); ++Index)
	{
		const int32 BoneIndex = BoneIndices[Index];
		if (ensure(InSkeleton.RetargetGlobalPose.IsValidIndex(BoneIndex)))
		{
			RefPoseGlobalTransforms.Emplace(InSkeleton.RetargetGlobalPose[BoneIndex]);
		}
	}

	// get the local space of the chain in retarget pose
	RefPoseLocalTransforms.SetNum(RefPoseGlobalTransforms.Num());
	FillTransformsWithLocalSpaceOfChain(InSkeleton, InSkeleton.RetargetGlobalPose, BoneIndices, RefPoseLocalTransforms);

	// initialize storage for current local transforms
	CurrentLocalTransforms = RefPoseLocalTransforms;
	
	// store chain parent data
	ChainParentBoneIndex = InSkeleton.GetParentIndex(BoneIndices[0]);
	ChainParentInitialGlobalTransform = FTransform::Identity;
	if (ChainParentBoneIndex != INDEX_NONE)
	{
		ChainParentInitialGlobalTransform = InSkeleton.RetargetGlobalPose[ChainParentBoneIndex];
	}
}

void FResolvedBoneChain::GetWarnings(const FRetargetSkeleton& Skeleton, FIKRigLogger& Log) const
{
	// warn if START bone not found
	if (!bFoundStartBone)
	{
		Log.LogWarning( FText::Format(
			LOCTEXT("MissingStartBone", "IK Retargeter bone chain, {0}, could not find start bone, {1} in mesh {2}"),
			FText::FromName(ChainName),
			FText::FromName(StartBone),
			FText::FromString(Skeleton.SkeletalMesh->GetName())));
	}
	
	// warn if END bone not found
	if (!bFoundEndBone)
	{
		Log.LogWarning( FText::Format(
			LOCTEXT("MissingEndBone", "IK Retargeter bone chain, {0}, could not find end bone, {1} in mesh {2}"),
			FText::FromName(ChainName), FText::FromName(EndBone), FText::FromString(Skeleton.SkeletalMesh->GetName())));
	}

	// warn if END bone was not a child of START bone
	if (bFoundEndBone && !bEndIsStartOrChildOfStart)
	{
		Log.LogWarning( FText::Format(
			LOCTEXT("EndNotChildtOfStart", "IK Retargeter bone chain, {0}, end bone, '{1}' was not a child of the start bone '{2}'."),
			FText::FromName(ChainName), FText::FromName(EndBone), FText::FromName(StartBone)));
	}

	// cannot retarget chain if all the bones are sitting directly on each other
	if (InitialChainLength <= UE_KINDA_SMALL_NUMBER)
	{
		Log.LogWarning( FText::Format(
			LOCTEXT("FailedParamOfChain", "IK Retargeter bone chain, {0}, was unable to be normalized. Chain too short."),
			FText::FromName(ChainName)));
	}
}

FTransform FResolvedBoneChain::GetTransformAtChainParam(const TArray<FTransform>& Transforms, const double& Param) const
{
	check(Transforms.Num() == Params.Num());
	
	if (Params.Num() == 1)
	{
		return Transforms[0];
	}
	
	if (Param < UE_KINDA_SMALL_NUMBER)
	{
		return Transforms[0];
	}

	if (Param > 1.0f - UE_KINDA_SMALL_NUMBER)
	{
		return Transforms.Last();
	}

	for (int32 ChainIndex=1; ChainIndex<Params.Num(); ++ChainIndex)
	{
		const double CurrentParam = Params[ChainIndex];
		if (CurrentParam <= Param)
		{
			continue;
		}
		
		const double PrevParam = Params[ChainIndex-1];
		const double PercentBetweenParams = (Param - PrevParam) / (CurrentParam - PrevParam);
		const FTransform& Prev = Transforms[ChainIndex-1];
		const FTransform& Next = Transforms[ChainIndex];
		const FVector Position = FMath::Lerp(Prev.GetTranslation(), Next.GetTranslation(), PercentBetweenParams);
		const FQuat Rotation = FQuat::FastLerp(Prev.GetRotation(), Next.GetRotation(), PercentBetweenParams).GetNormalized();
		const FVector Scale = FMath::Lerp(Prev.GetScale3D(), Next.GetScale3D(), PercentBetweenParams);
		
		return FTransform(Rotation,Position, Scale);
	}

	checkNoEntry();
	return FTransform::Identity;
}

double FResolvedBoneChain::GetStretchAtParam(
	const TArray<FTransform>& InitialTransforms,
	const TArray<FTransform>& CurrentTransforms,
	const double& Param) const
{
	check(InitialTransforms.Num() == CurrentTransforms.Num() && InitialTransforms.Num() == Params.Num());

	// chain only has 1 bone, so it can't stretch
	if (Params.Num() <= 1)
	{
		return 1.0;
	}

	// start of chain cannot stretch
	if (Param < UE_KINDA_SMALL_NUMBER)
	{
		return 1.0;
	}
	
	// end of chain always uses last bone
	if (Param > 1.0 - UE_KINDA_SMALL_NUMBER)
	{
		const int32 Last = InitialTransforms.Num() - 1;
		const int32 Prev = Last - 1;
		const double InitialLength = (InitialTransforms[Last].GetTranslation() - InitialTransforms[Prev].GetTranslation()).Length();
		const double CurrentLength = (CurrentTransforms[Last].GetTranslation() - CurrentTransforms[Prev].GetTranslation()).Length();
	}

	// find the bone associated with this parameter
	double ClosestParamDistance = TNumericLimits<double>::Max();
	int32 ClosestBoneChainIndex = INDEX_NONE;
	for (int32 ChainIndex=0; ChainIndex<Params.Num(); ++ChainIndex)
	{
		double ParamDistance = FMath::Abs(Params[ChainIndex] - Param);
		if (ParamDistance < ClosestParamDistance)
		{
			ClosestParamDistance = ParamDistance;
			ClosestBoneChainIndex = ChainIndex;
		}
	}

	int32 BoneStartIndex = ClosestBoneChainIndex-1;
	int32 BoneEndIndex = ClosestBoneChainIndex;

	if (ClosestBoneChainIndex == 0)
	{
		BoneStartIndex = 0;
		BoneEndIndex = 1;
	}

	// calculate the ratio of the current to the initial length of the closest bone
	const double InitialLength = (InitialTransforms[BoneStartIndex].GetTranslation() - InitialTransforms[BoneEndIndex].GetTranslation()).Length();
	const double CurrentLength = (CurrentTransforms[BoneStartIndex].GetTranslation() - CurrentTransforms[BoneEndIndex].GetTranslation()).Length();
	return (InitialLength < UE_KINDA_SMALL_NUMBER ? 1.0 : CurrentLength / InitialLength);
}

double FResolvedBoneChain::GetChainLength(const TArray<FTransform>& Transforms)
{
	double TotalLength = 0.0f;
	for (int32 ChainIndex = 1; ChainIndex < Transforms.Num(); ++ChainIndex)
	{
		const FVector Start = Transforms[ChainIndex - 1].GetTranslation();
		const FVector End = Transforms[ChainIndex].GetTranslation();
		TotalLength += static_cast<float>(FVector::Dist(Start, End));
	}
	return TotalLength;
}

void FResolvedBoneChain::FillTransformsWithLocalSpaceOfChain(
	const FRetargetSkeleton& Skeleton,
	const TArray<FTransform>& InGlobalPose,
	const TArray<int32>& InBoneIndices,
	TArray<FTransform>& OutLocalTransforms)
{
	check(InBoneIndices.Num() == OutLocalTransforms.Num())
	
	for (int32 ChainIndex=0; ChainIndex<InBoneIndices.Num(); ++ChainIndex)
	{
		const int32 BoneIndex = InBoneIndices[ChainIndex];
		const int32 ParentIndex = Skeleton.GetParentIndex(BoneIndex);
		if (ParentIndex == INDEX_NONE)
		{
			// root is always in "global" space
			OutLocalTransforms[ChainIndex] = InGlobalPose[BoneIndex];
			continue;
		}

		const FTransform& ChildGlobalTransform = InGlobalPose[BoneIndex];
		const FTransform& ParentGlobalTransform = InGlobalPose[ParentIndex];
		OutLocalTransforms[ChainIndex] = ChildGlobalTransform.GetRelativeTransform(ParentGlobalTransform);
	}
}

void FResolvedBoneChain::FillTransformsWithGlobalRefPoseOfChain(
	const FRetargetSkeleton& Skeleton,
	const TArray<FTransform>& InGlobalPose,
	const TArray<int32>& InBoneIndices,
	TArray<FTransform>& OutGlobalTransforms)
{
	check(InBoneIndices.Num() == OutGlobalTransforms.Num())
	
	// update chain current transforms to the retarget pose in global space
	for (int32 ChainIndex=0; ChainIndex<InBoneIndices.Num(); ++ChainIndex)
	{
		// update first bone in chain based on the incoming parent
		if (ChainIndex == 0)
		{
			const int32 BoneIndex = InBoneIndices[ChainIndex];
			OutGlobalTransforms[ChainIndex] = Skeleton.GetGlobalRetargetPoseOfSingleBone(BoneIndex, InGlobalPose);
		}
		else
		{
			// all subsequent bones in chain are based on previous parent
			const int32 BoneIndex = InBoneIndices[ChainIndex];
			const FTransform& ParentGlobalTransform = OutGlobalTransforms[ChainIndex-1];
			const FTransform& ChildLocalTransform = Skeleton.RetargetLocalPose[BoneIndex];
			OutGlobalTransforms[ChainIndex] = ChildLocalTransform * ParentGlobalTransform;
		}
	}
}

TArray<FTransform> FResolvedBoneChain::GetChainTransformsFromPose(const TArray<FTransform>& InPose) const
{
	TArray<FTransform> Transforms;
	Transforms.Reset(BoneIndices.Num());
	for (const int32 BoneIndex : BoneIndices)
	{
		Transforms.Add(InPose[BoneIndex]);
	}
	return MoveTemp(Transforms);
}

void FResolvedBoneChain::CalculateBoneParameters(FIKRigLogger& Log)
{
	Params.Reset();
	
	// special case, a single-bone chain
	if (RefPoseGlobalTransforms.Num() == 1)
	{
		Params.Add(1.0f);
		return;
	}

	// calculate bone lengths in chain and accumulate total length
	TArray<float> BoneDistances;
	InitialChainLength = 0.0f;
	BoneDistances.Add(0.0f);
	for (int32 i=1; i<RefPoseGlobalTransforms.Num(); ++i)
	{
		InitialChainLength += static_cast<float>((RefPoseGlobalTransforms[i].GetTranslation() - RefPoseGlobalTransforms[i-1].GetTranslation()).Size());
		BoneDistances.Add(InitialChainLength);
	}

	// very small chains will not retarget correctly, this will generate a warning
	const float Divisor = InitialChainLength > UE_KINDA_SMALL_NUMBER ? InitialChainLength : UE_KINDA_SMALL_NUMBER;

	// calc each bone's param along length
	for (int32 i=0; i<RefPoseGlobalTransforms.Num(); ++i)
	{
		Params.Add(BoneDistances[i] / Divisor); 
	}
}

bool FRetargeterBoneChains::Initialize(
	const UIKRetargeter* InRetargetAsset,
	const FRetargetSkeleton& InSourceSkeleton,
	const FRetargetSkeleton& InTargetSkeleton,
	FIKRigLogger& InLog)
{
	Reset();

	// get source and target IK Rig assets
	const UIKRigDefinition* SourceIKRig = InRetargetAsset->GetIKRig(ERetargetSourceOrTarget::Source);
	const UIKRigDefinition* TargetIKRig = InRetargetAsset->GetIKRig(ERetargetSourceOrTarget::Target);
	if (!ensure(SourceIKRig && TargetIKRig))
	{
		InLog.LogError(LOCTEXT("MissingIKRig", "IK Retargeter either a source or target IK Rig asset."));
		return false;
	}
	
	// load ALL bone chains on source and target (ops may use them even if they aren't mapped)
	auto LoadChains = [](
		const FRetargetSkeleton& InRetargetSkeleton,
		const TArray<FBoneChain>& InBoneChains,
		FIKRigLogger& InLog,
		TArray<FResolvedBoneChain>& OutResolvedChains)
	{
		for (const FBoneChain& BoneChain : InBoneChains)
		{
			FResolvedBoneChain NewChain(BoneChain, InRetargetSkeleton, InLog);
			NewChain.GetWarnings(InRetargetSkeleton, InLog);
			if (NewChain.IsValid())
			{
				OutResolvedChains.Add(NewChain);
			}
		}
	};
	LoadChains(InSourceSkeleton, SourceIKRig->GetRetargetChains(), InLog, SourceBoneChains);
	LoadChains(InTargetSkeleton, TargetIKRig->GetRetargetChains(), InLog, TargetBoneChains);

	// sort the chains based on their StartBone's index
	auto ChainsSorter = [this](const FResolvedBoneChain& A, const FResolvedBoneChain& B)
	{
		const int32 IndexA = A.BoneIndices.Num() > 0 ? A.BoneIndices[0] : INDEX_NONE;
		const int32 IndexB = B.BoneIndices.Num() > 0 ? B.BoneIndices[0] : INDEX_NONE;
		if (IndexA == IndexB)
		{
			// fallback to sorting alphabetically
			return A.ChainName.LexicalLess(B.ChainName);
		}
		return IndexA < IndexB;
	};
	SourceBoneChains.Sort(ChainsSorter);
	TargetBoneChains.Sort(ChainsSorter);

	// load the chain mapping for each target chain (loads INDEX_NONE for any unmapped chains)
	bool bFoundAtLeastOneMappedChain = true;
	const FRetargetChainMapping& ChainNameMappings = InRetargetAsset->GetChainMapping();
	for (int32 TargetBoneChainIndex = 0; TargetBoneChainIndex<TargetBoneChains.Num(); TargetBoneChainIndex++)
	{
		const FResolvedBoneChain& ResolvedTargetChain = TargetBoneChains[TargetBoneChainIndex];
		FName SourceChainName = ChainNameMappings.GetChainMappedTo(ResolvedTargetChain.ChainName, ERetargetSourceOrTarget::Target);
		if (SourceChainName == NAME_None)
		{
			ChainMapping.Add(INDEX_NONE);
			continue;
		}

		// find the index of the source chain to map to
		int32 SourceChainIndex = SourceBoneChains.IndexOfByPredicate([&SourceChainName](const FResolvedBoneChain& Value)
		{
			return Value.ChainName == SourceChainName;
		});

		// log a warning if the user has mapped a target chain to a source chain that doesn't exist (ill formed data)
		if (SourceChainName!=NAME_None && SourceChainIndex==INDEX_NONE)
		{
			InLog.LogWarning( FText::Format(
			LOCTEXT("MissingTargetChain", "IK Retargeter has a target bone chain: {0} that is mapped to a non-existant source chain."),
			FText::FromString(ResolvedTargetChain.ChainName.ToString())));
		}

		bFoundAtLeastOneMappedChain &= SourceChainIndex != INDEX_NONE;
		ChainMapping.Add(SourceChainIndex);
	}

	bIsInitialized = bFoundAtLeastOneMappedChain;
	return bIsInitialized;
}

const TArray<FResolvedBoneChain>& FRetargeterBoneChains::GetResolvedBoneChains(ERetargetSourceOrTarget SourceOrTarget) const
{
	return SourceOrTarget == ERetargetSourceOrTarget::Source ? SourceBoneChains : TargetBoneChains;
}

int32 FRetargeterBoneChains::GetIndexOfBoneChainByName(const FName InChainName, const ERetargetSourceOrTarget SourceOrTarget) const
{
	const TArray<FResolvedBoneChain>& ResolvedBoneChains = GetResolvedBoneChains(SourceOrTarget);
	return ResolvedBoneChains.IndexOfByPredicate([InChainName](const FResolvedBoneChain& Value)
	{
		return Value.ChainName == InChainName;
	});
}

const FResolvedBoneChain* FRetargeterBoneChains::GetSourceChainMappedToTargetChain(const FName InTargetChainName) const
{
	const int32 TargetChainIndex = GetIndexOfBoneChainByName(InTargetChainName, ERetargetSourceOrTarget::Target);
	if (ChainMapping.IsValidIndex(TargetChainIndex))
	{
		const int32 SourceChainIndex = ChainMapping[TargetChainIndex];
		if (SourceBoneChains.IsValidIndex(SourceChainIndex))
		{
			return &SourceBoneChains[SourceChainIndex];
		}
	}
	return nullptr;
}

const FResolvedBoneChain* FRetargeterBoneChains::GetResolvedBoneChainByName(
	const FName InChainName,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	const TArray<FResolvedBoneChain>& ResolvedBoneChains = SourceOrTarget == ERetargetSourceOrTarget::Source ? SourceBoneChains : TargetBoneChains;
	const FResolvedBoneChain* FoundChain = ResolvedBoneChains.FindByPredicate([InChainName](const FResolvedBoneChain& Value)
	{
		return Value.ChainName == InChainName;
	});
	return FoundChain;
}

const FResolvedBoneChain* FRetargeterBoneChains::GetResolvedBoneChainByIndex(
	const int32 InChainIndex,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	const TArray<FResolvedBoneChain>& ResolvedBoneChains = SourceOrTarget == ERetargetSourceOrTarget::Source ? SourceBoneChains : TargetBoneChains;
	if (ResolvedBoneChains.IsValidIndex(InChainIndex))
	{
		return &ResolvedBoneChains[InChainIndex];
	}

	return nullptr;
}

const TArray<int32>& FRetargeterBoneChains::GetChainMappings() const
{
	return ChainMapping;
}

void FRetargeterBoneChains::UpdatePoseFromSkeleton(const FRetargetSkeleton& InSkeleton, const ERetargetSourceOrTarget SourceOrTarget)
{
	TArray<FResolvedBoneChain>& BoneChainsToUpdate = SourceOrTarget == ERetargetSourceOrTarget::Source ? SourceBoneChains : TargetBoneChains;
	for (FResolvedBoneChain& BoneChain : BoneChainsToUpdate)
	{
		BoneChain.UpdatePoseFromSkeleton(InSkeleton);
	}
}

void FRetargeterBoneChains::Reset()
{
	SourceBoneChains.Reset();
	TargetBoneChains.Reset();
	ChainMapping.Reset();
	bIsInitialized = false;
}

void FBasePoseCopier::CopyPoseFromSource(
	const FName InRootBoneToCopy,
	const FRetargetSkeleton& InSourceSkeleton,
	const FTargetSkeleton& InTargetSkeleton,
	TArray<FTransform>& InOutSourcePose,
	TArray<FTransform>& OutTargetGlobalPose,
	TArray<FTransform>& OutTargetInputLocalPose,
	FIKRigLogger& Log)
{
	// check if we need to rebuild the cached bone mapping
	if (SourceToTargetBoneIndexMap.IsEmpty() || InRootBoneToCopy != RootBoneToCopy)
	{
		Initialize(InRootBoneToCopy, InSourceSkeleton, InTargetSkeleton, Log);
	}
	
	// copy source bones directly to the target (no retargeting)
	for (const TPair<int32, int32>& Pair : SourceToTargetBoneIndexMap)
	{
		const int32 SourceIndex = Pair.Value;
		const int32 TargetIndex = Pair.Key;

		// copy the pose in local space (this matches CopyPoseFromMesh behavior)
		const int32 TargetParentIndex = InTargetSkeleton.GetParentIndex(TargetIndex);
		const FTransform TargetParentGlobal = TargetParentIndex != INDEX_NONE ? OutTargetGlobalPose[TargetParentIndex] : FTransform::Identity;
		const int32 SourceParentIndex = InSourceSkeleton.GetParentIndex(SourceIndex);
		const FTransform SourceParentGlobal = SourceParentIndex != INDEX_NONE ? InOutSourcePose[SourceParentIndex] : FTransform::Identity;
		const FTransform& SourceGlobal = InOutSourcePose[SourceIndex];
		const FTransform& SourceLocal = SourceGlobal.GetRelativeTransform(SourceParentGlobal);

		// convert to global space and store
		OutTargetGlobalPose[TargetIndex] = SourceLocal * TargetParentGlobal;
	}

	// update children of RootBoneToCopy that were not in the source
	for (int32 TargetChildIndex : ChildrenToUpdate)
	{
		const int32 ParentIndex = InTargetSkeleton.GetParentIndex(TargetChildIndex);
		const FTransform ParentGlobalTransform = ParentIndex != INDEX_NONE ? OutTargetGlobalPose[ParentIndex] : FTransform::Identity;
		const FTransform ChildLocalTransform = InTargetSkeleton.InputLocalPose[TargetChildIndex];
		OutTargetGlobalPose[TargetChildIndex] = ChildLocalTransform * ParentGlobalTransform;
	}
	
	// update input local pose to reflect the newly copied pose
	// (this local pose is used when updating intermediate bones in subsequent retargeting steps)
	const int32 TargetRootBoneToCopyIndex = RootBoneToCopy == NAME_None ? InTargetSkeleton.BoneNames.Num() : InTargetSkeleton.FindBoneIndexByName(RootBoneToCopy);
	const int32 ParentOfCopyRootIndex = InTargetSkeleton.GetParentIndex(TargetRootBoneToCopyIndex);
	InTargetSkeleton.UpdateLocalTransformsBelowBone(ParentOfCopyRootIndex, OutTargetInputLocalPose, InTargetSkeleton.OutputGlobalPose);
}

void FBasePoseCopier::Initialize(
	const FName InRootBoneToCopy,
	const FRetargetSkeleton& InSourceSkeleton,
	const FTargetSkeleton& InTargetSkeleton,
	FIKRigLogger& Log)
{
	// store the root bone we initialized with
	RootBoneToCopy = InRootBoneToCopy;

	// find the roots to copy from
	const int32 SourceRootBoneToCopyIndex = RootBoneToCopy == NAME_None ? 0 : InSourceSkeleton.FindBoneIndexByName(RootBoneToCopy);
	const int32 TargetRootBoneToCopyIndex = RootBoneToCopy == NAME_None ? 0 : InTargetSkeleton.FindBoneIndexByName(RootBoneToCopy);

	// warn if user specified a root bone but it wasn't found
	if (RootBoneToCopy != NAME_None)
	{
		if (SourceRootBoneToCopyIndex == INDEX_NONE)
		{
			Log.LogWarning( FText::Format(
				LOCTEXT("MissingSourceRootToCopyFrom", "The root bone to copy from, {0} was not found in the source mesh {1}"),
				FText::FromName(RootBoneToCopy), FText::FromString(InSourceSkeleton.SkeletalMesh->GetName())));
		}

		if (TargetRootBoneToCopyIndex == INDEX_NONE)
		{
			Log.LogWarning( FText::Format(
				LOCTEXT("MissingTargetRootToCopyFrom", "The root bone to copy from, {0} was not found in the target mesh {1}"),
				FText::FromName(RootBoneToCopy), FText::FromString(InSourceSkeleton.SkeletalMesh->GetName())));
		}
	}

	// update the mapping from source-to-target bones (by name)
	SourceToTargetBoneIndexMap.Reset();
	for (int32 SourceBoneIndex=0; SourceBoneIndex<InSourceSkeleton.BoneNames.Num(); ++SourceBoneIndex)
	{
		// filter out bones above the RootBoneToCopy
		if (SourceRootBoneToCopyIndex != INDEX_NONE &&
			SourceBoneIndex != SourceRootBoneToCopyIndex &&
			!InSourceSkeleton.IsParentOf(SourceRootBoneToCopyIndex, SourceBoneIndex))
		{
			continue;
		}
	
		// filter out bones not in the target skeleton
		const int32 TargetBoneIndex = InTargetSkeleton.FindBoneIndexByName(InSourceSkeleton.BoneNames[SourceBoneIndex]);
		if (TargetBoneIndex == INDEX_NONE)
		{
			continue;
		}
	
		// store map of source/target bones in common
		SourceToTargetBoneIndexMap.Emplace(TargetBoneIndex, SourceBoneIndex);
	}

	// cache list of children that need updated
	ChildrenToUpdate.Reset();
	const int32 LastBranchIndex = InTargetSkeleton.GetCachedEndOfBranchIndex(TargetRootBoneToCopyIndex);
	const bool bIsLeafBone = LastBranchIndex == INDEX_NONE;
	if (!bIsLeafBone)
	{
		for (int32 ChildBoneIndex = TargetRootBoneToCopyIndex + 1; ChildBoneIndex <= LastBranchIndex; ChildBoneIndex++)
		{
			if (SourceToTargetBoneIndexMap.Contains(ChildBoneIndex))
			{
				continue;
			}

			ChildrenToUpdate.Add(ChildBoneIndex);
		}
	}
}

void FIKRetargetProcessor::Initialize(
		const USkeletalMesh* SourceSkeletalMesh,
		const USkeletalMesh* TargetSkeletalMesh,
		const UIKRetargeter* InRetargeterAsset,
		const FRetargetProfile& InRetargetProfile,
		const bool bSuppressWarnings)
{
	check(InRetargeterAsset && SourceSkeletalMesh && TargetSkeletalMesh);
	
	// don't attempt reinitialization unless inputs have changed
	const bool bSameTargetMesh = TargetSkeleton.SkeletalMesh == TargetSkeletalMesh;
	const bool bSameSourceMesh = SourceSkeleton.SkeletalMesh == SourceSkeletalMesh;
	const bool bSameAsset = RetargeterAsset == InRetargeterAsset;
	const bool bSameAssetVersion = AssetVersionInitializedWith == InRetargeterAsset->GetVersion();
	if (bSameAsset && bSameAssetVersion && bSameTargetMesh && bSameSourceMesh)
	{
		return;
	}
	
	// assumed initialization fails unless we get to the bottom of this function
	bIsInitialized = false;

	// record source asset
	RetargeterAsset = InRetargeterAsset;
	if (!RetargeterAsset)
	{
		Log.LogError(LOCTEXT("MissingRetargetAsset", "IK Retargeter unable to initialize because no IK Retargeter asset was supplied."));
		return;
	}

	const UIKRigDefinition* SourceIKRig = RetargeterAsset->GetIKRig(ERetargetSourceOrTarget::Source);
	const UIKRigDefinition* TargetIKRig = RetargeterAsset->GetIKRig(ERetargetSourceOrTarget::Target);

	// check prerequisite assets
	if (!SourceSkeletalMesh)
	{
		Log.LogError(LOCTEXT("MissingSourceMesh", "IK Retargeter unable to initialize. Missing source Skeletal Mesh asset."));
		return;
	}
	if (!TargetSkeletalMesh)
	{
		Log.LogError(LOCTEXT("MissingTargetMesh", "IK Retargeter unable to initialize. Missing target Skeletal Mesh asset."));
		return;
	}
	if (!SourceIKRig)
	{
		Log.LogError(LOCTEXT("MissingSourceIKRig", "IK Retargeter unable to initialize. Missing source IK Rig asset."));
		return;
	}
	if (!TargetIKRig)
	{
		Log.LogError(LOCTEXT("MissingTargetIKRig", "IK Retargeter unable to initialize. Missing target IK Rig asset."));
		return;
	}
	
	// initialize source skeleton
	SourceSkeleton.Initialize(
		SourceSkeletalMesh,
		SourceIKRig->GetRetargetChains(),
		RetargeterAsset->GetCurrentRetargetPoseName(ERetargetSourceOrTarget::Source),
		RetargeterAsset->GetCurrentRetargetPose(ERetargetSourceOrTarget::Source),
		SourceIKRig->GetRetargetRoot(),
		GetSourceScaleFactor());
	
	// initialize target skeleton
	TargetSkeleton.Initialize(
		TargetSkeletalMesh,
		TargetIKRig->GetRetargetChains(),
		RetargeterAsset->GetCurrentRetargetPoseName(ERetargetSourceOrTarget::Target),
		RetargeterAsset->GetCurrentRetargetPose(ERetargetSourceOrTarget::Target),
		TargetIKRig->GetRetargetRoot());

	// resolve all bone chains onto the skeletons
	AllBoneChains.Initialize(RetargeterAsset, SourceSkeleton, TargetSkeleton, Log);

	// record which chain each bone belongs to (must be done AFTER BoneChains.Initialize())
	SourceSkeleton.FillPerBoneChainNames(AllBoneChains.GetResolvedBoneChains(ERetargetSourceOrTarget::Source));
	TargetSkeleton.FillPerBoneChainNames(AllBoneChains.GetResolvedBoneChains(ERetargetSourceOrTarget::Target));

	// setup the goal container
	ResetIKRigGoalContainer();

	// initialize the retargeting ops
	InitializeOpStack(RetargeterAsset->GetRetargetOps(), InRetargetProfile);
	
	// determine which bones are retargeted and run PostInitialize() on each op
	PostInitializeOpStack();

	// confirm for the user that the retargeter is initialized
	Log.LogInfo(FText::Format(
			LOCTEXT("SuccessfulInit", "Success! The IK Retargeter is ready to transfer animation from the source, {0} to the target, {1}"),
			FText::FromString(SourceSkeletalMesh->GetName()), FText::FromString(TargetSkeletalMesh->GetName())));
	
	bIsInitialized = true;
	AssetVersionInitializedWith = RetargeterAsset->GetVersion();
#if WITH_EDITOR
	RetargeterInitialized.Broadcast();
#endif
}

void FIKRetargetProcessor::ResetIKRigGoalContainer()
{
	// fill the goal container with all the goals in the IK Rig
	const UIKRigDefinition* TargetIKRig = RetargeterAsset->GetIKRig(ERetargetSourceOrTarget::Target);
	GoalContainer.FillWithGoalArray(TargetIKRig->GetGoalArray());
	
	// set all goals to be additive (ops may adjust them)
	for (FIKRigGoal& Goal : GoalContainer.GetGoalArray())
	{
		Goal.PositionSpace = EIKRigGoalSpace::Additive;
		Goal.RotationSpace = EIKRigGoalSpace::Additive;
		Goal.Position = FVector::ZeroVector;
		Goal.Rotation = FRotator::ZeroRotator;
	}
}

bool FIKRetargetProcessor::InitializeOpStack(
	const TArray<FInstancedStruct>& OpsFromAsset,
	const FRetargetProfile& InRetargetProfile)
{
	bool bAllOpsInitialized = true;
	
	// create copies of all the ops in the asset
	OpStack.Reset(OpsFromAsset.Num());
	for (const FInstancedStruct& AssetOpStruct : OpsFromAsset)
	{
		if (!ensure(AssetOpStruct.IsValid()))
		{
			// this can happen if asset references deleted op type which should only happen during development (if at all)
			Log.LogWarning(LOCTEXT("UnknownOP", "IK Retargeter, '{0}' has null/unknown op in it. Please reload the asset to remove it."));
			continue;
		}

		// create a copy of the op
		int32 NewOpIndex = OpStack.Emplace(AssetOpStruct);
		// apply the profile settings to the op (may be different than what was loaded from the asset)
		InRetargetProfile.ApplyOpProfilesToOpStruct(OpStack[NewOpIndex], NewOpIndex, ECopyOpSettingsContext::PreInitialize);
		
		// initialize it
		FIKRetargetOpBase& NewOp = OpStack[NewOpIndex].GetMutable<FIKRetargetOpBase>();
		NewOp.Initialize(*this, SourceSkeleton, TargetSkeleton, Log);
		
		
#if WITH_EDITOR
		FIKRetargetOpBase* AssetOp = const_cast<FIKRetargetOpBase*>(AssetOpStruct.GetPtr<FIKRetargetOpBase>());
		FIKRetargetOpSettingsBase* AssetOpSettings = AssetOp->GetSettings();
		// asset instance gets reference to running editor instance
		AssetOpSettings->EditorInstance = NewOp.GetSettings();
		// references the skeletons are used for bone selector widgets in the details panel
		AssetOpSettings->SourceSkeletonAsset = SourceSkeleton.SkeletalMesh->GetSkeleton();
		AssetOpSettings->TargetSkeletonAsset = TargetSkeleton.SkeletalMesh->GetSkeleton();
#endif
	}

	if (!bAllOpsInitialized)
	{
		Log.LogWarning(FText(LOCTEXT("PostOperationInitError", "One (or more) of the retarget operations has warnings. See output log for details.")));
	}
	
	return bAllOpsInitialized;
}

void FIKRetargetProcessor::PostInitializeOpStack()
{
	// gather retargeted bones from each op
	TSet<int32> AllRetargetedBones;
	for (FInstancedStruct& OpStruct : OpStack)
	{
		FIKRetargetOpBase& Op = OpStruct.GetMutable<FIKRetargetOpBase>();
		if (Op.IsEnabled() && Op.IsInitialized())
		{
			Op.CollectRetargetedBones(AllRetargetedBones);
		}
	}
	// store retargeted bone mask on target skeleton
	TargetSkeleton.SetRetargetedBones(AllRetargetedBones);

	// run PostInitialize() on all ops
	for (FInstancedStruct& OpStruct : OpStack)
	{
		FIKRetargetOpBase& Op = OpStruct.GetMutable<FIKRetargetOpBase>();
		if (Op.IsEnabled() && Op.IsInitialized())
		{
			Op.PostInitialize(*this, SourceSkeleton, TargetSkeleton, Log);
		}
	}
}

TArray<FTransform>&  FIKRetargetProcessor::RunRetargeter(
	TArray<FTransform>& InSourceGlobalPose,
	const FRetargetProfile& InProfile,
	const float InDeltaTime)
{
	if (!ensure(bIsInitialized))
	{
		return InSourceGlobalPose;
	}
	
#if WITH_EDITOR
	// validate system running the retargeter has stripped all the scale out of the incoming pose
	for (const FTransform& Transform : InSourceGlobalPose)
	{
		const bool bHasNoScale = Transform.GetScale3D().Equals(FVector::OneVector);
		ensureMsgf(bHasNoScale, TEXT("Found scale values on incoming pose in retarget processor. Scale should be baked into translation and set to 1,1,1. "));
	}
#endif

	// apply the retargeting settings
	ApplyProfileAtRuntime(InProfile);

	// applying settings can cause the retargeter to require reinitialization (when enabling/disabling IK on a chain)
	// we should be able to safely reinitialize here because we are already initialized or it wouldn't pass the check() at the top
	if (!IsInitialized())
	{
		constexpr bool bSuppressWarnings = false;
		Initialize(
			SourceSkeleton.SkeletalMesh,
			TargetSkeleton.SkeletalMesh,
			RetargeterAsset,
			InProfile,
			bSuppressWarnings);

		if (!IsInitialized())
		{
			// something went wrong during reinit, bail out and return the input pose
			return TargetSkeleton.OutputGlobalPose;	
		}
	}
	
	// generate the pose to start retargeting from
	GenerateBasePoses(InSourceGlobalPose);

	// reset all goals (ops may pose / adjust them)
	ResetIKRigGoalContainer();
	
	// run the stack of retargeting operations
	RunRetargetOps(InDeltaTime, InSourceGlobalPose, TargetSkeleton.OutputGlobalPose);
	
	return TargetSkeleton.OutputGlobalPose;
}

void FIKRetargetProcessor::ScaleSourcePose(TArray<FTransform>& InOutSourceGlobalPose) const
{
	// scale the input pose
	const double SourceScaleFactor = GetSourceScaleFactor();
	if (!FMath::IsNearlyEqual(SourceScaleFactor, 1.0f))
	{
		for (FTransform& SourceBoneTransform : InOutSourceGlobalPose)
		{
			SourceBoneTransform.SetTranslation(SourceBoneTransform.GetTranslation() * SourceScaleFactor);
		}
	}
}

void FIKRetargetProcessor::GenerateBasePoses(TArray<FTransform>& InSourceGlobalPose)
{
	// start from the retarget pose
	TargetSkeleton.OutputGlobalPose = TargetSkeleton.RetargetGlobalPose;
	TargetSkeleton.InputLocalPose = TargetSkeleton.RetargetLocalPose;

	// partially override with input pose
	FName CopyBasePoseRootBoneName;
	if (ShouldCopyBasePose(CopyBasePoseRootBoneName))
	{
		// do a straight copy of bone transforms from the source (no retargeting!)
		BasePoseCopier.CopyPoseFromSource(
			CopyBasePoseRootBoneName,
			SourceSkeleton,
			TargetSkeleton,
			InSourceGlobalPose,
			TargetSkeleton.OutputGlobalPose,
			TargetSkeleton.InputLocalPose,
			Log);
	}
}

void FIKRetargetProcessor::RunRetargetOps(
	const double InDeltaTime,
	const TArray<FTransform>& InSourceGlobalPose,
	TArray<FTransform>& OutTargetGlobalPose)
{
	for (FInstancedStruct& OpStruct : OpStack)
	{
		FIKRetargetOpBase& Op = OpStruct.GetMutable<FIKRetargetOpBase>();
		if (Op.IsEnabled() && Op.IsInitialized())
		{
			Op.Run(*this, InDeltaTime, InSourceGlobalPose, OutTargetGlobalPose);
		}
	}
}

TArray<const FIKRetargetOpBase*> FIKRetargetProcessor::GetRetargetOpsByType(const UScriptStruct* OpType) const
{
	TArray<const FIKRetargetOpBase*> Ops;

	for (const FInstancedStruct& OpStruct : OpStack)
	{
		if (OpStruct.GetScriptStruct()->IsChildOf(OpType))
		{
			const FIKRetargetOpBase* Op = OpStruct.GetPtr<FIKRetargetOpBase>();
			Ops.Add(Op);
		}
	}

	return MoveTemp(Ops);
}

void FIKRetargetProcessor::OnPlaybackReset()
{
	for (FInstancedStruct& OpStruct : OpStack)
	{
		FIKRetargetOpBase& Op = OpStruct.GetMutable<FIKRetargetOpBase>();
		Op.OnPlaybackReset();
	}
}

void FIKRetargetProcessor::OnAnimGraphPreUpdateMainThread(
	USkeletalMeshComponent& SourceMeshComponent,
	USkeletalMeshComponent& TargetMeshComponent)
{
	for (FInstancedStruct& OpStruct : OpStack)
	{
		FIKRetargetOpBase& Op = OpStruct.GetMutable<FIKRetargetOpBase>();
		Op.AnimGraphPreUpdateMainThread(SourceMeshComponent, TargetMeshComponent);
	}
}

void FIKRetargetProcessor::OnAnimGraphEvaluateAnyThread(FPoseContext& Output)
{
	for (FInstancedStruct& OpStruct : OpStack)
	{
		FIKRetargetOpBase& Op = OpStruct.GetMutable<FIKRetargetOpBase>();
		Op.AnimGraphEvaluateAnyThread(Output);
	}
}

bool FIKRetargetProcessor::WasInitializedWithTheseAssets(
	const USkeletalMesh* InSourceMesh,
	const USkeletalMesh* InTargetMesh,
	const UIKRetargeter* InRetargetAsset) const
{
	// not initialized at all
	if (!IsInitialized())
	{
		return false;
	}

	// check that the retarget asset is the same as what we initialized with
	const bool bSameAsset = InRetargetAsset == RetargeterAsset;
	const bool bSameVersion = AssetVersionInitializedWith == InRetargetAsset->GetVersion();
	if (!(bSameAsset && bSameVersion))
	{
		// asset has been modified in a way that requires reinitialization
		return false;
	}

	// check that both the source and target skeletal meshes are the same as what we initialized with
	const FRetargetSkeleton& SourceRetargetSkeleton = GetSkeleton(ERetargetSourceOrTarget::Source);
	const FRetargetSkeleton& TargetRetargetSkeleton = GetSkeleton(ERetargetSourceOrTarget::Target);
	const bool bSourceMatches = InSourceMesh == SourceRetargetSkeleton.SkeletalMesh;
	const bool bTargetMatches = InTargetMesh == TargetRetargetSkeleton.SkeletalMesh;
	if (!(bSourceMatches && bTargetMatches))
	{
		// skeletal mesh swapped out
		return false;
	}

	// check that the number of bones are the same as what we initialized with
	const bool bSourceHasSameNumberOfBones = InSourceMesh->GetRefSkeleton().GetNum() == SourceRetargetSkeleton.BoneNames.Num();
	const bool bTargetHasSameNumberOfBones = InTargetMesh->GetRefSkeleton().GetNum() == TargetRetargetSkeleton.BoneNames.Num();
	if (!(bSourceHasSameNumberOfBones && bTargetHasSameNumberOfBones))
	{
		// skeletal mesh modified
		return false;
	}
	
	return true;
}

#if WITH_EDITOR

bool FIKRetargetProcessor::IsBoneInAMappedChain(
	const FName BoneName,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	ensure(bIsInitialized);
	
	// NOTE: cannot use Skeleton.IsBoneRetargeted because that only exists
	// on the target skeleton and this function needs to work for either skeleton

	// bone must exist
	const FRetargetSkeleton& Skeleton = GetSkeleton(SourceOrTarget);
	const int32 BoneIndex = Skeleton.FindBoneIndexByName(BoneName);
	if (BoneIndex == INDEX_NONE)
	{
		return false;
	}

	// retarget root is always retargeted
	const FName RootBoneName = GetPelvisBone(SourceOrTarget);
	if (BoneName == RootBoneName)
	{
		return true;
	}
	
	// bones must be in a chain
	const FName ChainThatContainsBone = Skeleton.ChainThatContainsBone[BoneIndex];
	if (ChainThatContainsBone == NAME_None)
	{
		
		return false;
	}
	
	// bone must be in a successfully resolved chain
	const FResolvedBoneChain* Chain = AllBoneChains.GetResolvedBoneChainByName(ChainThatContainsBone, SourceOrTarget);
	if (!Chain)
	{
		return false;
	}

	// bone's chain must be mapped to alternate chain (source-to-target or vice versa)
	const FName MappedChain = GetChainMappedToChain(Chain->ChainName, SourceOrTarget);
	if (MappedChain == NAME_None)
	{
		return false;
	}
	
	return true;
}

int32 FIKRetargetProcessor::GetBoneIndexFromName(
	const FName BoneName,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	return GetSkeleton(SourceOrTarget).FindBoneIndexByName(BoneName);
}

const FRetargeterBoneChains& FIKRetargetProcessor::GetBoneChains()
{
	ensure(bIsInitialized);
	return AllBoneChains;
}

FName FIKRetargetProcessor::GetChainNameForBone(const FName BoneName, const ERetargetSourceOrTarget SourceOrTarget) const
{
	const bool bUseSource = SourceOrTarget == ERetargetSourceOrTarget::Source;
	const FRetargetSkeleton& Skeleton = bUseSource ? SourceSkeleton : TargetSkeleton;
	const int32 BoneIndex = GetBoneIndexFromName(BoneName, SourceOrTarget);
	const FName RootBoneName = GetPelvisBone(SourceOrTarget);
	if (BoneName == RootBoneName)
	{
		return FName("Retarget Root");
	}

	return Skeleton.ChainThatContainsBone[BoneIndex];
}

FTransform FIKRetargetProcessor::GetGlobalRetargetPoseAtParam(
	const FName InChainName,
	const float Param,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	if (const FResolvedBoneChain* Chain = GetBoneChains().GetResolvedBoneChainByName(InChainName, SourceOrTarget))
	{
		return Chain->GetTransformAtChainParam(Chain->RefPoseGlobalTransforms, Param);
	}

	checkNoEntry();
	return FTransform::Identity;
}

FTransform FIKRetargetProcessor::GetRetargetPoseBoneTransform(
	const FName InBoneName,
	const ERetargetSourceOrTarget SourceOrTarget,
	ERetargetBoneSpace BoneSpace) const
{
	const int32 BoneIndex = GetBoneIndexFromName(InBoneName, SourceOrTarget);
	if (!ensure(BoneIndex != INDEX_NONE))
	{
		return FTransform::Identity;
	}

	const FRetargetSkeleton& Skeleton = GetSkeleton(SourceOrTarget);
	return BoneSpace == ERetargetBoneSpace::Global ? Skeleton.RetargetGlobalPose[BoneIndex] : Skeleton.RetargetLocalPose[BoneIndex];
}

float FIKRetargetProcessor::GetParamOfBoneInChain(
	const FName InBoneName,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	const FName ChainName = GetChainNameForBone(InBoneName, SourceOrTarget);
	const FResolvedBoneChain* Chain = GetBoneChains().GetResolvedBoneChainByName(ChainName, SourceOrTarget);
	if (!Chain)
	{
		return INDEX_NONE;
	}

	const int32 BoneIndexInSkeleton = GetBoneIndexFromName(InBoneName, SourceOrTarget);
	const int32 BoneIndexInChain =  Chain->BoneIndices.Find(BoneIndexInSkeleton);
	return Chain->Params[BoneIndexInChain];
}

FName FIKRetargetProcessor::GetClosestBoneToParam(
	const FName InChainName, 
	const float InParam,
	const ERetargetSourceOrTarget SourceOrTarget) const
{
	const FResolvedBoneChain* Chain = GetBoneChains().GetResolvedBoneChainByName(InChainName, SourceOrTarget);
	if (!ensure(Chain != nullptr))
	{
		return NAME_None;
	}
	
	const FRetargetSkeleton& Skeleton = GetSkeleton(SourceOrTarget);
	if (Chain->BoneIndices.Num() == 1 || InParam < 0.0f)
	{
		return Skeleton.BoneNames[Chain->BoneIndices[0]];
	}

	float ClosestDistance = TNumericLimits<float>::Max();
	int32 ChainIndexOfClosestBone = 0;
	for (int32 ChainIndex = 0; ChainIndex < Chain->Params.Num(); ++ChainIndex)
	{
		const float DistanceToParam = FMath::Abs(Chain->Params[ChainIndex] - InParam);
		if (DistanceToParam <= ClosestDistance)
		{
			ChainIndexOfClosestBone = ChainIndex;
			ClosestDistance = DistanceToParam;
		}
	}

	return Skeleton.BoneNames[Chain->BoneIndices[ChainIndexOfClosestBone]];
}

FName FIKRetargetProcessor::GetChainMappedToChain(
	const FName InChainName,
	const ERetargetSourceOrTarget InSourceOrTarget) const
{
	int32 IndexOfChain = GetBoneChains().GetIndexOfBoneChainByName(InChainName, InSourceOrTarget);
	const TArray<int32>& ChainMappings = GetBoneChains().GetChainMappings();
	
	if (InSourceOrTarget == ERetargetSourceOrTarget::Target)
	{
		// find the mapped source chain
		const TArray<FResolvedBoneChain>& SourceChains = GetBoneChains().GetResolvedBoneChains(ERetargetSourceOrTarget::Source);
		int32 IndexOfMappedSourceChain = ChainMappings[IndexOfChain];
		return SourceChains.IsValidIndex(IndexOfMappedSourceChain) ? SourceChains[IndexOfMappedSourceChain].ChainName : NAME_None;
	}
	else
	{
		// find the mapped target chain
		const TArray<FResolvedBoneChain>& TargetChains = GetBoneChains().GetResolvedBoneChains(ERetargetSourceOrTarget::Target);
		for (int32 TargetChainIndex = 0; TargetChainIndex < ChainMappings.Num(); ++TargetChainIndex)
		{
			if (ChainMappings[TargetChainIndex] == IndexOfChain)
			{
				return TargetChains.IsValidIndex(TargetChainIndex) ? TargetChains[TargetChainIndex].ChainName : NAME_None;
			}
		}
	}

	return NAME_None;
}

void FIKRetargetProcessor::DebugDrawAllOps(
	FPrimitiveDrawInterface* InPDI,
	const FTransform& InComponentTransform,
	const FIKRetargetDebugDrawState& EditorState) const
{
	const float ComponentScale = static_cast<float>(InComponentTransform.GetScale3D().GetMax());
	
	for (const FInstancedStruct& OpStruct : OpStack)
	{
		const FIKRetargetOpBase* Op = OpStruct.GetPtr<FIKRetargetOpBase>();
		if (Op->IsEnabled() && Op->IsInitialized())
		{
			Op->DebugDraw(InPDI, InComponentTransform, ComponentScale, EditorState);
		}
	}
}

void FIKRetargetProcessor::DebugDrawOpAtIndex(
	const int32 InOpIndex,
	FPrimitiveDrawInterface* InPDI,
	const FTransform& InComponentTransform,
	const FIKRetargetDebugDrawState& EditorState) const
{
	if (!OpStack.IsValidIndex(InOpIndex))
	{
		return;
	}

	const FIKRetargetOpBase* Op = OpStack[InOpIndex].GetPtr<FIKRetargetOpBase>();
	if (Op->IsEnabled() && Op->IsInitialized())
	{
		const float ComponentScale = static_cast<float>(InComponentTransform.GetScale3D().GetMax());
		Op->DebugDraw(InPDI, InComponentTransform, ComponentScale, EditorState);
	}
}

#endif

const FRetargetSkeleton& FIKRetargetProcessor::GetSkeleton(ERetargetSourceOrTarget SourceOrTarget) const
{
	return SourceOrTarget == ERetargetSourceOrTarget::Source ? SourceSkeleton : TargetSkeleton;
}

FTargetSkeleton& FIKRetargetProcessor::GetTargetSkeleton()
{
	return TargetSkeleton;
}

const FTargetSkeleton& FIKRetargetProcessor::GetTargetSkeleton() const
{
	return TargetSkeleton;
}

bool FIKRetargetProcessor::IsInitialized() const
{
	return bIsInitialized;
}

void FIKRetargetProcessor::SetNeedsInitialized()
{
	bIsInitialized = false;

	if (RetargeterAsset)
	{
		RetargeterAsset->IncrementVersion(); // triggers re-init
	}
}

void FIKRetargetProcessor::ApplyProfileAtRuntime(const FRetargetProfile& Profile)
{
	// apply op settings from the profile
	for (int32 OpIndex=0; OpIndex < OpStack.Num(); ++OpIndex)
	{
		Profile.ApplyOpProfilesToOpStruct(OpStack[OpIndex], OpIndex, ECopyOpSettingsContext::Runtime);
	}

	// apply flag to force IK off
	bIKForcedOff = Profile.bForceAllIKOff;
	
	// apply retarget poses specified in the profile
	// NOTE: must be done AFTER applying op settings because it uses the SourceScaleFactor in the ScaleSourceOp settings
	UpdateRetargetPoseAtRuntime(Profile.SourceRetargetPoseName, ERetargetSourceOrTarget::Source);
	UpdateRetargetPoseAtRuntime(Profile.TargetRetargetPoseName, ERetargetSourceOrTarget::Target);
}

void FIKRetargetProcessor::UpdateRetargetPoseAtRuntime(
	const FName NewRetargetPoseName,
	ERetargetSourceOrTarget SourceOrTarget)
{
	const FIKRetargetPose* NewRetargetPose = RetargeterAsset->GetRetargetPoseByName(SourceOrTarget, NewRetargetPoseName);
	if (!NewRetargetPose)
	{
		return; // retarget pose not found
	}

	const bool bIsSource = SourceOrTarget == ERetargetSourceOrTarget::Source;
	FRetargetSkeleton& RetargetSkeleton = bIsSource ? SourceSkeleton : TargetSkeleton;
	const bool bSameRetargetPose = RetargetSkeleton.RetargetPoseName == NewRetargetPoseName;
	const bool bSameVersion = RetargetSkeleton.RetargetPoseVersion == NewRetargetPose->GetVersion();
	const double SourceScaleFactor = GetSourceScaleFactor();
	const bool bSameGlobalScale = bIsSource ? FMath::IsNearlyEqual(RetargetSkeleton.RetargetPoseScale, SourceScaleFactor) : true;
	if (bSameRetargetPose && bSameVersion && bSameGlobalScale)
	{
		return; // retarget pose has not changed since it was initialized
	}
	
	const FName PelvisBoneName = GetPelvisBone(SourceOrTarget);
	if (PelvisBoneName == NAME_None)
	{
		return; // cannot regenerate pose without a pelvis bone
	}

	// re-generate the retarget pose
	const double ScaleFactor = SourceOrTarget == ERetargetSourceOrTarget::Source ? SourceScaleFactor : 1.0;
	RetargetSkeleton.GenerateRetargetPose(NewRetargetPoseName, NewRetargetPose, PelvisBoneName, ScaleFactor);

	// re-load the updated pose into the bone chains
	AllBoneChains.UpdatePoseFromSkeleton(RetargetSkeleton, SourceOrTarget);

	// re-initialize the op stack (ops sometimes cache retarget poses
	for (FInstancedStruct& OpStruct : OpStack)
	{
		FIKRetargetOpBase* Op = OpStruct.GetMutablePtr<FIKRetargetOpBase>();
		Op->Initialize(*this, SourceSkeleton, TargetSkeleton, Log);
	}
}

FName FIKRetargetProcessor::GetPelvisBone(ERetargetSourceOrTarget SourceOrTarget) const
{
	// first try get it from a pelvis of
	const FIKRetargetPelvisMotionOp* PelvisMotionOp = GetFirstRetargetOpOfType<FIKRetargetPelvisMotionOp>();
	if (PelvisMotionOp)
	{
		FName PelvisNameFromOp = PelvisMotionOp->GetPelvisBoneName(SourceOrTarget);
		if (PelvisNameFromOp != NAME_None)
		{
			return PelvisNameFromOp;
		}
	}

	// fallback to going directly to the IK Rig
	const UIKRigDefinition* IKRigAsset = GetRetargetAsset()->GetIKRig(SourceOrTarget);
	if (IKRigAsset)
	{
		return IKRigAsset->GetRetargetRoot();
	}

	return NAME_None;
}

bool FIKRetargetProcessor::ShouldCopyBasePose(FName& OutCopyBasePoseRoot) const
{
	// first try get it from the processor
	const FIKRetargetCopyBasePoseOp* CopyBasePoseOp = GetFirstRetargetOpOfType<FIKRetargetCopyBasePoseOp>(ERetargetOpsToSearch::ProcessorOps);
	// if the processor doesn't have the op, check the asset
	CopyBasePoseOp = CopyBasePoseOp ? CopyBasePoseOp : GetFirstRetargetOpOfType<FIKRetargetCopyBasePoseOp>(ERetargetOpsToSearch::AssetOps);
	if (CopyBasePoseOp && CopyBasePoseOp->IsEnabled())
	{
		OutCopyBasePoseRoot = CopyBasePoseOp->Settings.CopyBasePoseRoot;
		return CopyBasePoseOp->Settings.bCopyBasePose;
	}

	// off by default
	OutCopyBasePoseRoot = NAME_None;
	return false;
}

double FIKRetargetProcessor::GetSourceScaleFactor() const
{
	// first try get it from the processor
	const FIKRetargetScaleSourceOp* ScaleSourceOp = GetFirstRetargetOpOfType<FIKRetargetScaleSourceOp>(ERetargetOpsToSearch::ProcessorOps);
	// if the processor doesn't have the op, check the asset
	ScaleSourceOp = ScaleSourceOp ? ScaleSourceOp : GetFirstRetargetOpOfType<FIKRetargetScaleSourceOp>(ERetargetOpsToSearch::AssetOps);
	if (ScaleSourceOp && ScaleSourceOp->IsEnabled())
	{
		return ScaleSourceOp->Settings.SourceScaleFactor;
	}

	// if no source scale op is present, then we don't do any scaling
	return 1.0;
}

#undef LOCTEXT_NAMESPACE

