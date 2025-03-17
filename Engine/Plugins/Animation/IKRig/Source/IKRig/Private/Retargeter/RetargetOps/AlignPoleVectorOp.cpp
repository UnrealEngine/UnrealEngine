// Copyright Epic Games, Inc. All Rights Reserved.

#include "Retargeter/RetargetOps/AlignPoleVectorOp.h"

#include "Engine/SkeletalMesh.h"
#include "Retargeter/IKRetargetProcessor.h"
#include "Retargeter/RetargetOps/StrideWarpingOp.h"

#define LOCTEXT_NAMESPACE "AlignPoleVectorOp"

bool FPoleVectorMatcher::Initialize(
	const FRetargetPoleVectorSettings* InSettings,
	const FResolvedBoneChain& InSourceBoneChain,
	const FResolvedBoneChain& InTargetBoneChain,
	const FRetargetSkeleton& InSourceSkeleton,
	const FRetargetSkeleton& InTargetSkeleton)
{
	Settings = InSettings;
	SourceBoneChain = &InSourceBoneChain;
	TargetBoneChain = &InTargetBoneChain;
	
	SourcePoleAxis = CalculateBestPoleAxisForChain(SourceBoneChain->BoneIndices, InSourceSkeleton.RetargetGlobalPose);
	TargetPoleAxis = CalculateBestPoleAxisForChain(TargetBoneChain->BoneIndices, InTargetSkeleton.RetargetGlobalPose);

	const FVector SourcePoleVector = CalculatePoleVector(SourcePoleAxis, SourceBoneChain->BoneIndices, InSourceSkeleton.RetargetGlobalPose);
	const FVector TargetPoleVector = CalculatePoleVector(TargetPoleAxis, TargetBoneChain->BoneIndices, InTargetSkeleton.RetargetGlobalPose);
	
	TargetToSourceAngularOffsetAtRefPose = static_cast<float>(FMath::Acos(FVector::DotProduct(TargetPoleVector, SourcePoleVector)));

	// cache indices of bones in chain (and their children recursively) excluding children of the end bone
	TArray<int32> AllChildrenIndices;
	InTargetSkeleton.GetChildrenIndicesRecursive(TargetBoneChain->BoneIndices[0],AllChildrenIndices);
	TArray<int32> ChildrenOfEndIndices = {TargetBoneChain->BoneIndices.Last()};
	InTargetSkeleton.GetChildrenIndicesRecursive(TargetBoneChain->BoneIndices.Last(),ChildrenOfEndIndices);
	AllChildrenWithinChain.Reset();
	for (int32 ChildIndex : AllChildrenIndices)
	{
		if (ChildrenOfEndIndices.Contains(ChildIndex))
		{
			continue;
		}
		AllChildrenWithinChain.Add(ChildIndex);
	}

	return true;
}

void FPoleVectorMatcher::MatchPoleVector(
	const TArray<FTransform> &SourceGlobalPose,
	const FRetargetSkeleton& TargetSkeleton,
	TArray<FTransform> &OutTargetGlobalPose)
{
	const bool bIsMatchingPoleVector = Settings->AlignAlpha > UE_KINDA_SMALL_NUMBER;
	const bool bIsOffsetingPoleVector = !FMath::IsNearlyZero(Settings->StaticAngularOffset);
	if (!(bIsMatchingPoleVector || bIsOffsetingPoleVector))
	{
		return;
	}
	
	// update local spaces of all bones within chain
	TArray<FTransform> LocalSpaces;
	for (const int32 ChildIndex : AllChildrenWithinChain)
	{
		const int32 ParentIndex = TargetSkeleton.ParentIndices[ChildIndex];
		if (ParentIndex == INDEX_NONE)
		{
			LocalSpaces.Add(OutTargetGlobalPose[ChildIndex]);
		}
		const FTransform& ChildGlobalTransform = OutTargetGlobalPose[ChildIndex];
		const FTransform& ParentGlobalTransform = OutTargetGlobalPose[ParentIndex];
		const FTransform LocalTransform = ChildGlobalTransform.GetRelativeTransform(ParentGlobalTransform);
		LocalSpaces.Add(LocalTransform);
	}

	// normalized vector pointing from root to tip of chain
	const FVector TargetChainAxisNorm = GetChainAxisNormalized(TargetBoneChain->BoneIndices, OutTargetGlobalPose);

	// calculate rotation to match the target to the source pole vector
	FQuat MatchingRotation = FQuat::Identity;
	if (bIsMatchingPoleVector)
	{
		const FVector SourcePoleVector = CalculatePoleVector(SourcePoleAxis, SourceBoneChain->BoneIndices, SourceGlobalPose);
		const FVector TargetPoleVector = CalculatePoleVector(TargetPoleAxis, TargetBoneChain->BoneIndices, OutTargetGlobalPose);
	
		const float RotateTargetToSource = static_cast<float>(FMath::Acos(FVector::DotProduct(SourcePoleVector, TargetPoleVector)));
		const float MatchPoleAngle = RotateTargetToSource - (Settings->MaintainOffset ? TargetToSourceAngularOffsetAtRefPose : 0);
		
		MatchingRotation = FQuat(TargetChainAxisNorm, MatchPoleAngle);
		MatchingRotation = FQuat::FastLerp(FQuat::Identity, MatchingRotation, Settings->AlignAlpha).GetNormalized();
	}

	// manual offset rotation
	FQuat OffsetRotation = FQuat::Identity;
	if (bIsOffsetingPoleVector)
	{
		OffsetRotation = FQuat(TargetChainAxisNorm,FMath::DegreesToRadians(Settings->StaticAngularOffset));
	}

	// rotate the base of the chain to match the pole vectors
	FTransform& BaseOfChain = OutTargetGlobalPose[TargetBoneChain->BoneIndices[0]];
	BaseOfChain.SetRotation(MatchingRotation * OffsetRotation * BaseOfChain.GetRotation());

	// now update global pose of all bones within chain
	for (int32 ChainIndex=0; ChainIndex < AllChildrenWithinChain.Num(); ++ChainIndex)
	{
		const int32 ChildIndex = AllChildrenWithinChain[ChainIndex];
		const int32 ParentIndex = TargetSkeleton.ParentIndices[ChildIndex];
		if (ParentIndex == INDEX_NONE)
		{
			// root always in global space already, no conversion required
			OutTargetGlobalPose[ChildIndex] = LocalSpaces[ChainIndex];
			return; 
		}
		const FTransform& ChildLocalTransform = LocalSpaces[ChainIndex];
		const FTransform& ParentGlobalTransform = OutTargetGlobalPose[ParentIndex];
		OutTargetGlobalPose[ChildIndex] = ChildLocalTransform * ParentGlobalTransform;
	}
}

EAxis::Type FPoleVectorMatcher::CalculateBestPoleAxisForChain(
	const TArray<int32>& InBoneIndices,
	const TArray<FTransform>& InGlobalPose)
{
	check(!InBoneIndices.IsEmpty());

	TArray<EAxis::Type> PreferredAxes;

	// handle 1-bone case, there is no "chain" to speak of just a single bone
	// so we arbitrarily pick an axis and move on... realistically, this feature is fairly meaningless for a single bone
	if (InBoneIndices.Num() == 1)
	{
		return EAxis::Y;
	}
	
	const FVector ChainOrigin = InGlobalPose[InBoneIndices[0]].GetLocation();
	const FVector ChainAxisNormal = (InGlobalPose[InBoneIndices.Last()].GetLocation() - ChainOrigin).GetSafeNormal();
	const EAxis::Type MostDifferentAxis = GetMostDifferentAxis(InGlobalPose[InBoneIndices[0]], ChainAxisNormal);
	return MostDifferentAxis;
}

FVector FPoleVectorMatcher::CalculatePoleVector(
	const EAxis::Type& PoleAxis,
	const TArray<int32>& BoneIndices,
	const TArray<FTransform>& GlobalPose)
{
	check(!BoneIndices.IsEmpty())

	const FVector ChainNormal = GetChainAxisNormalized(BoneIndices, GlobalPose);
	const FVector UnitPoleAxis = GlobalPose[BoneIndices[0]].GetUnitAxis(PoleAxis);
	const FVector PoleVector = FVector::VectorPlaneProject(UnitPoleAxis, ChainNormal);
	return PoleVector.GetSafeNormal();
}

EAxis::Type FPoleVectorMatcher::GetMostDifferentAxis(
	const FTransform& Transform,
	const FVector& InNormal)
{
	float MostDifferentDot = 2.0f;
	EAxis::Type MostDifferentAxis = EAxis::Y;
	const TArray<EAxis::Type> CardinalAxes = {EAxis::X, EAxis::Y, EAxis::Z};
	for (const EAxis::Type Axis : CardinalAxes)
	{
		const FVector AxisVector = Transform.GetUnitAxis(Axis);
		const float AbsAxisDotNormal = static_cast<float>(FMath::Abs(FVector::DotProduct(AxisVector, InNormal)));
		if (AbsAxisDotNormal < MostDifferentDot)
		{
			MostDifferentDot = AbsAxisDotNormal;
			MostDifferentAxis = Axis;
		}
	}

	return MostDifferentAxis;
}

FVector FPoleVectorMatcher::GetChainAxisNormalized(
	const TArray<int32>& BoneIndices,
	const TArray<FTransform>& GlobalPose)
{
	const FVector ChainOrigin = GlobalPose[BoneIndices[0]].GetLocation();
	const FVector ChainAxis = GlobalPose[BoneIndices.Last()].GetLocation() - ChainOrigin;
	return ChainAxis.GetSafeNormal();
}

bool FRetargetPoleVectorSettings::operator==(const FRetargetPoleVectorSettings& Other) const
{
	return FMath::IsNearlyEqualByULP(AlignAlpha,Other.AlignAlpha)
		&& FMath::IsNearlyEqualByULP(StaticAngularOffset, Other.StaticAngularOffset)
		&& MaintainOffset == Other.MaintainOffset;
}

void FIKRetargetAlignPoleVectorOpSettings::MergePoleVectorSettings(const FRetargetPoleVectorSettings& InSettingsToMerge)
{
	for (FRetargetPoleVectorSettings& ChainToAlign : ChainsToAlign)
	{
		if (ChainToAlign.TargetChainName == InSettingsToMerge.TargetChainName)
		{
			// settings exist for that chain, so update them
			ChainToAlign = InSettingsToMerge;
			return;
		}
	}

	// new settings, so add them
	ChainsToAlign.Add(InSettingsToMerge);
}

bool FIKRetargetAlignPoleVectorOp::Initialize(
	const FIKRetargetProcessor& InProcessor,
	const FRetargetSkeleton& InSourceSkeleton,
	const FTargetSkeleton& InTargetSkeleton,
	FIKRigLogger& InLog)
{
	bIsInitialized = false;

	PoleVectorMatchers.Reset();

	// spin through all the mapped retarget bone chains and load them
	const FRetargeterBoneChains& BoneChains = InProcessor.GetBoneChains();
	for (const FRetargetPoleVectorSettings& ChainSettings : Settings.ChainsToAlign)
	{
		const FResolvedBoneChain* TargetBoneChain = BoneChains.GetResolvedBoneChainByName(ChainSettings.TargetChainName, ERetargetSourceOrTarget::Target);
		if (TargetBoneChain == nullptr)
		{
			InLog.LogWarning( FText::Format(
			LOCTEXT("PoleVectorOpMissingChain", "Align Pole Vector Op: chain data is out of sync with IK Rig. Missing target chain, '{0}."),
			FText::FromName(ChainSettings.TargetChainName)));
			continue;
		}

		// which source chain was this target chain mapped to?
		const FResolvedBoneChain* SourceBoneChain = BoneChains.GetSourceChainMappedToTargetChain(ChainSettings.TargetChainName);
		if (SourceBoneChain == nullptr)
		{
			InLog.LogWarning( FText::Format(
			LOCTEXT("PoleVectorOpMissingSource", "Align Pole Vector Op: missing source chain. Cannot align a pole vector without a source chain, '{0}."),
			FText::FromName(ChainSettings.TargetChainName)));
			continue;
		}
		
		// initialize the mapped pair of source/target bone chains
		FPoleVectorMatcher PoleVectorMatcher;
		const bool bPoleVectorMatcherInitialized = PoleVectorMatcher.Initialize(
			&ChainSettings,
			*SourceBoneChain,
			*TargetBoneChain,
			InSourceSkeleton,
			InTargetSkeleton);
		if (!bPoleVectorMatcherInitialized)
		{
			InLog.LogWarning( FText::Format(
				LOCTEXT("PoleVectorOpFailedInit", "Align Pole Vector Op: failed to initialize pole matching for chain, '{0}', on Skeletal Mesh: '{1}'"),
				FText::FromName(ChainSettings.TargetChainName), FText::FromString(InTargetSkeleton.SkeletalMesh->GetName())));
			return false;
		}

		// store valid chain pair to be retargeted
		PoleVectorMatchers.Add(PoleVectorMatcher);
	}

	bIsInitialized = !PoleVectorMatchers.IsEmpty();
	return bIsInitialized;
}

void FIKRetargetAlignPoleVectorOp::Run(
	FIKRetargetProcessor& InProcessor,
	const double InDeltaTime,
	const TArray<FTransform>& InSourceGlobalPose,
	TArray<FTransform>& OutTargetGlobalPose)
{
	const FTargetSkeleton& TargetSkeleton = InProcessor.GetTargetSkeleton();
	for (FPoleVectorMatcher& PoleVectorMatcher : PoleVectorMatchers)
	{
		PoleVectorMatcher.MatchPoleVector(InSourceGlobalPose, TargetSkeleton, OutTargetGlobalPose);
	}
}

FIKRetargetOpSettingsBase* FIKRetargetAlignPoleVectorOp::GetSettings()
{
	return &Settings;
}

void FIKRetargetAlignPoleVectorOp::SetSettings(const FIKRetargetOpSettingsBase* InSettings)
{
	const FIKRetargetAlignPoleVectorOpSettings* NewSettings = reinterpret_cast<const FIKRetargetAlignPoleVectorOpSettings*>(InSettings);
	
	// copy settings only for chains that the op has initialized
	for (const FRetargetPoleVectorSettings& NewChainSettings : NewSettings->ChainsToAlign)
	{
		for (FRetargetPoleVectorSettings& ChainSettings : Settings.ChainsToAlign)
		{
			if (ChainSettings.TargetChainName == NewChainSettings.TargetChainName)
			{
				ChainSettings = NewChainSettings;
			}
		}
	}
}

const UScriptStruct* FIKRetargetAlignPoleVectorOp::GetSettingsType() const
{
	return FIKRetargetAlignPoleVectorOpSettings::StaticStruct();
}

const UScriptStruct* FIKRetargetAlignPoleVectorOp::GetType() const
{
	return FIKRetargetAlignPoleVectorOp::StaticStruct();
}

const UClass* FIKRetargetAlignPoleVectorOp::GetControllerType() const
{
	return UIKRetargetAlignPoleVectorController::StaticClass();
}

#if WITH_EDITOR
FText FIKRetargetAlignPoleVectorOp::GetWarningMessage() const
{
	if (!bIsInitialized && Settings.ChainsToAlign.IsEmpty())
	{
		return LOCTEXT("NoChainsAssigned", "Not initialized. No chains assigned.");
	}
	
	return FIKRetargetOpBase::GetWarningMessage();
}

void FIKRetargetAlignPoleVectorOp::SetChainSettingsToDefault(const FName& InChainName)
{
	for (FRetargetPoleVectorSettings& ChainToAlign : Settings.ChainsToAlign)
	{
		if (ChainToAlign.TargetChainName == InChainName)
		{
			ChainToAlign = FRetargetPoleVectorSettings(InChainName);
			return;
		}
	}
}

bool FIKRetargetAlignPoleVectorOp::AreChainSettingsAtDefault(const FName& InChainName)
{
	for (FRetargetPoleVectorSettings& ChainToAlign : Settings.ChainsToAlign)
	{
		if (ChainToAlign.TargetChainName == InChainName)
		{
			return ChainToAlign == FRetargetPoleVectorSettings(InChainName);
		}
	}
	
	return true;
}
#endif

FIKRetargetAlignPoleVectorOpSettings UIKRetargetAlignPoleVectorController::GetSettings()
{
	return *reinterpret_cast<FIKRetargetAlignPoleVectorOpSettings*>(OpToControl->GetSettings());
}

void UIKRetargetAlignPoleVectorController::SetSettings(FIKRetargetAlignPoleVectorOpSettings InSettings)
{
	OpToControl->SetSettings(&InSettings);
}

#undef LOCTEXT_NAMESPACE
