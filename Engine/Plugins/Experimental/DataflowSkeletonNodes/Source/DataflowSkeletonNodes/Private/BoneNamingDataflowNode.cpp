// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BoneNamingDataflowNode.h"

#include "SkeletonBoneNamingDebug.h"
#include "SkeletonBoneNamingPlanHubbed.h"
#include "SkeletonBoneNamingPlansSimple.h"

FBoneNamingDataflowNode::FBoneNamingDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Skeleton);
	RegisterOutputConnection(&Skeleton, &Skeleton);

	// Default joint names. A default member initializer would apply equally (USTRUCTs honor them,
	// as FQuadrupedBoneNamingDataflowNode's do); assigning here is a style choice, not a requirement.
	ForeLegJointNames = { TEXT("clavicle"), TEXT("upperarm"), TEXT("lowerarm"), TEXT("wrist"), TEXT("hand"), TEXT("finger") };
	HindLegJointNames = { TEXT("thigh"), TEXT("calf"), TEXT("foot"), TEXT("ball"), TEXT("toe") };
	WingJointNames    = { TEXT("wing_shoulder"), TEXT("wing_humerus"), TEXT("wing_radius"), TEXT("wing_wrist") };
	LimbJointNames    = { TEXT("thigh"), TEXT("calf"), TEXT("foot"), TEXT("ball"), TEXT("toe") };
}

void FBoneNamingDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&Skeleton))
	{
		return;
	}

	const FDataflowSkeleton& InSkeleton =
		GetValue(Context, &Skeleton);

	FDataflowSkeleton Output;
	bool bRan = false;

	switch (BodyPlan)
	{
	case EBoneNamingBodyPlan::Biped:
	{
		DataflowSkeletonNodes::BoneNaming::FBipedNamingPlanParams Params;
		Params.bSymmetrize       = bSymmetrizeBiped;
		Params.SpikeMaxBoneCount = SpikeMaxBoneCount;
		Params.bFlipLeftRight    = bFlipBipedLeftRight;

		DataflowSkeletonNodes::BoneNaming::FPlanDiagnostics BipedDiag;
		BipedDiag.Info = [this, &Context, Out](const FString& Message)
		{
			Context.Info(FString::Printf(TEXT("BoneNaming: %s"), *Message), this, Out);
			UE_LOGF(LogDataflowBoneNaming, Display, "[BoneNaming|Biped] %ls", *Message);
		};
		BipedDiag.Warn = [this, &Context, Out](const FString& Message)
		{
			Context.Warning(FString::Printf(TEXT("BoneNaming: %s"), *Message), this, Out);
			UE_LOGF(LogDataflowBoneNaming, Warning, "[BoneNaming|Biped] %ls", *Message);
		};

		bRan = DataflowSkeletonNodes::BoneNaming::RunBipedNamingPlan(
			Params, InSkeleton, Output, BipedDiag);
		break;
	}

	case EBoneNamingBodyPlan::Quadruped:
	{
		DataflowSkeletonNodes::BoneNaming::FHubbedPlanParams Params;
		Params.ForeLegJointNames     = ForeLegJointNames;
		Params.HindLegJointNames     = HindLegJointNames;
		Params.WingJointNames        = WingJointNames;
		Params.NumLegs               = NumLegs;
		Params.NumLegJoints          = NumLegJoints;
		Params.NumWings              = NumWings;
		Params.WingFingerCount       = WingFingerCount;
		Params.SpineJointCount       = SpineJointCount;
		Params.NeckJointCount        = NeckJointCount;
		Params.TailJointCount        = TailJointCount;
		Params.ToeCountPerFoot       = ToeCountPerFoot;
		Params.SpikeMaxBoneCount     = SpikeMaxBoneCount;
		Params.MidlineLateralFraction = MidlineLateralFraction;
		Params.MinWingHeightGap       = MinWingHeightGap;
		Params.bFlipBodyAxis         = bFlipBodyAxis;
		Params.ChestRaiseZ           = ChestRaiseZ;
		Params.ChestForwardOffset    = ChestForwardOffset;
		Params.ClavicleRaiseFraction = ClavicleRaiseFraction;
		Params.bRaiseClavicles       = bRaiseClavicles;
		Params.bRaiseThighs          = bRaiseThighs;
		Params.bSymmetrizeLegPairs   = bSymmetrizeLegPairs;
		Params.bCapLegChains         = bCapLegChains;
		Params.HeadBoneOverride      = HeadBoneOverride;
		Params.ChestBoneOverride     = ChestBoneOverride;
		Params.PelvisBoneOverride    = PelvisBoneOverride;

		DataflowSkeletonNodes::BoneNaming::FPlanDiagnostics Diag;
		Diag.Info = [this, &Context, Out](const FString& Message)
		{
			Context.Info(FString::Printf(TEXT("BoneNaming: %s"), *Message), this, Out);
			UE_LOGF(LogDataflowBoneNaming, Display, "[BoneNaming|Hubbed] %ls", *Message);
		};
		Diag.Warn = [this, &Context, Out](const FString& Message)
		{
			Context.Warning(FString::Printf(TEXT("BoneNaming: %s"), *Message), this, Out);
			UE_LOGF(LogDataflowBoneNaming, Warning, "[BoneNaming|Hubbed] %ls", *Message);
		};

		bRan = DataflowSkeletonNodes::BoneNaming::RunHubbedPlan(Params, InSkeleton, Output, Diag);
		break;
	}

	case EBoneNamingBodyPlan::RadialLimb:
	{
		DataflowSkeletonNodes::BoneNaming::FRadialLimbPlanParams Params;
		Params.LateralThreshold   = LateralThreshold;
		Params.MaxJointsPerChain  = MaxJointsPerChain;
		Params.bEvenlySpaceJoints = bEvenlySpaceJoints;
		Params.MaxBodyJoints      = MaxBodyJoints;
		Params.bRerootAtBodyHub   = bRerootAtBodyHub;
		Params.LimbJointNames     = LimbJointNames;
		bRan = DataflowSkeletonNodes::BoneNaming::RunRadialLimbPlan(Params, InSkeleton, Output);
		break;
	}

	case EBoneNamingBodyPlan::SegmentedSpine:
	{
		DataflowSkeletonNodes::BoneNaming::FSegmentedSpinePlanParams Params;
		Params.bReverseSpineDirection = bReverseSpineDirection;
		Params.MaxJointsPerChain      = MaxJointsPerChain;
		bRan = DataflowSkeletonNodes::BoneNaming::RunSegmentedSpinePlan(Params, InSkeleton, Output);
		break;
	}

	case EBoneNamingBodyPlan::SegmentedBody:
	{
		DataflowSkeletonNodes::BoneNaming::FSegmentedBodyPlanParams Params;
		Params.NumLegJoints     = NumLegJoints;
		Params.LateralThreshold = LateralThreshold;
		Params.bFlipBodyAxis    = bFlipBodyAxis;
		bRan = DataflowSkeletonNodes::BoneNaming::RunSegmentedBodyPlan(Params, InSkeleton, Output);
		break;
	}

	default:
		// No enumerator matches (for example the unused value 0). Report it rather than silently
		// emitting nothing.
		Context.Error(FText::FromString(
			TEXT("BoneNaming: BodyPlan holds an unknown value. Select a body plan.")), this, Out);
		break;
	}

	if (bRan)
	{
		DataflowSkeletonNodes::DumpNamedSkeleton(TEXT("BoneNaming"), Output);
	}

	SetValue(Context, MoveTemp(Output), &Skeleton);
}
