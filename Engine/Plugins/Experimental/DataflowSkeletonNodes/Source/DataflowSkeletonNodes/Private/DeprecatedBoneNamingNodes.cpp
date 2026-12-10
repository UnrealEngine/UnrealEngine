// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DeprecatedBoneNamingNodes.h"

#include "SkeletonBoneNamingDebug.h"
#include "SkeletonBoneNamingPlanHubbed.h"
#include "SkeletonBoneNamingPlansSimple.h"

FBipedBoneNamingDataflowNode::FBipedBoneNamingDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&SkeletonIn);
	RegisterOutputConnection(&SkeletonOut);
}

void FBipedBoneNamingDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& InSkeleton =
		GetValue(Context, &SkeletonIn);

	// RunBipedPlan conforms to a template rig, which this deprecated node has no pin for.
	// Fail loudly and point at the replacement rather than quietly emitting nothing.
	Context.Error(FText::FromString(
		TEXT("BipedBoneNaming is deprecated. Replace it with the BoneNaming node set to ")
		TEXT("BodyPlan = Biped.")), this, Out);

	DataflowSkeletonNodes::BoneNaming::FBipedPlanParams Params;

	FDataflowSkeleton Output;
	if (DataflowSkeletonNodes::BoneNaming::RunBipedPlan(Params, InSkeleton, Output))
	{
		DataflowSkeletonNodes::DumpNamedSkeleton(TEXT("BipedBoneNaming"), Output);
	}

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}

FQuadrupedBoneNamingDataflowNode::FQuadrupedBoneNamingDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&SkeletonIn);
	RegisterOutputConnection(&SkeletonOut);
}

void FQuadrupedBoneNamingDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& InSkeleton =
		GetValue(Context, &SkeletonIn);

	// The quadruped is the hubbed plan with no wings. Its historical character - pairwise
	// left/right symmetrization and biped-style clavicle/thigh raising - is now expressed
	// as options on the shared plan rather than a separate emission path.
	DataflowSkeletonNodes::BoneNaming::FHubbedPlanParams Params;
	// These assets were authored against the absolute-angle classification and manual
	// counts; keep them on that path so their output is unchanged until migrated.
	Params.bUseLegacyAngleClassification = true;
	Params.ForeLegJointNames     = ForeLegJointNames;
	Params.HindLegJointNames     = HindLegJointNames;
	Params.NumLegs               = NumLegs;
	Params.NumLegJoints          = NumLegJoints;
	Params.NumWings              = 0;
	Params.SpineJointCount       = SpineJointCount;
	Params.NeckJointCount        = NeckJointCount;
	Params.TailJointCount        = TailJointCount;
	Params.ChestRaiseZ           = ChestRaiseZ;
	Params.ChestForwardOffset    = ChestForwardOffset;
	Params.ClavicleRaiseFraction = ClavicleRaiseFraction;
	Params.bFlipBodyAxis         = bFlipBodyAxis;
	Params.HeadBoneOverride      = HeadBoneOverride;

	// Legacy quadruped character: raise clavicles/thighs and symmetrize each limb pair.
	Params.bRaiseClavicles     = true;
	Params.bRaiseThighs        = true;
	Params.bSymmetrizeLegPairs = true;

	// The legacy node consumed the whole walked leg chain rather than capping it, so
	// overflow bones were absorbed instead of reappearing under raw input names.
	Params.bCapLegChains = false;

	// The legacy node used plain adjacency degree for hub finding, i.e. no spike discount.
	Params.SpikeMaxBoneCount = 0;

	// ThighPlacement is intentionally not forwarded: the shared plan has no thigh-placement
	// step, so the property is kept only so existing graphs keep loading.

	DataflowSkeletonNodes::BoneNaming::FPlanDiagnostics Diag;
	Diag.Info = [this, &Context, Out](const FString& Message)
	{
		Context.Info(FString::Printf(TEXT("QuadrupedBoneNaming: %s"), *Message), this, Out);
	};
	Diag.Warn = [this, &Context, Out](const FString& Message)
	{
		Context.Warning(FString::Printf(TEXT("QuadrupedBoneNaming: %s"), *Message), this, Out);
	};

	FDataflowSkeleton Output;
	if (DataflowSkeletonNodes::BoneNaming::RunHubbedPlan(Params, InSkeleton, Output, Diag))
	{
		DataflowSkeletonNodes::DumpNamedSkeleton(TEXT("QuadrupedBoneNaming"), Output);
	}

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}

FDragonBoneNamingDataflowNode::FDragonBoneNamingDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&SkeletonIn);
	RegisterOutputConnection(&SkeletonOut);

	// Default joint names. A default member initializer would apply equally (USTRUCTs honor them,
	// as FQuadrupedBoneNamingDataflowNode's do); assigning here is a style choice, not a requirement.
	ForeLegJointNames = { TEXT("clavicle"), TEXT("upperarm"), TEXT("lowerarm"), TEXT("wrist"), TEXT("hand"), TEXT("finger") };
	HindLegJointNames = { TEXT("thigh"), TEXT("calf"), TEXT("foot"), TEXT("ball"), TEXT("toe") };
	WingJointNames    = { TEXT("wing_shoulder"), TEXT("wing_humerus"), TEXT("wing_radius"), TEXT("wing_wrist") };
}

void FDragonBoneNamingDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& InSkeleton =
		GetValue(Context, &SkeletonIn);

	DataflowSkeletonNodes::BoneNaming::FHubbedPlanParams Params;
	// These assets were authored against the absolute-angle classification and manual
	// counts; keep them on that path so their output is unchanged until migrated.
	Params.bUseLegacyAngleClassification = true;
	Params.ForeLegJointNames     = ForeLegJointNames;
	Params.HindLegJointNames     = HindLegJointNames;
	Params.WingJointNames        = WingJointNames;
	Params.NumLegs               = NumLegs;
	Params.NumLegJoints          = NumLegJoints;
	Params.NumWings              = NumWings;
	Params.WingFingerCount       = WingFingerCount;
	Params.WingAngleThreshold    = WingAngleThreshold;
	Params.ToeCountPerFoot       = ToeCountPerFoot;
	Params.SpineJointCount       = SpineJointCount;
	Params.NeckJointCount        = NeckJointCount;
	Params.TailJointCount        = TailJointCount;
	Params.SpikeMaxBoneCount     = SpikeMaxBoneCount;
	Params.ChestRaiseZ           = ChestRaiseZ;
	Params.ChestForwardOffset    = ChestForwardOffset;
	Params.ClavicleRaiseFraction = ClavicleRaiseFraction;
	Params.bRaiseClavicles       = bRaiseClavicles;
	Params.bRaiseThighs          = bRaiseThighs;
	Params.bFlipBodyAxis         = bFlipBodyAxis;
	Params.HeadBoneOverride      = HeadBoneOverride;
	Params.ChestBoneOverride     = ChestBoneOverride;
	Params.PelvisBoneOverride    = PelvisBoneOverride;

	DataflowSkeletonNodes::BoneNaming::FPlanDiagnostics Diag;
	Diag.Info = [this, &Context, Out](const FString& Message)
	{
		Context.Info(FString::Printf(TEXT("DragonBoneNaming: %s"), *Message), this, Out);
	};
	Diag.Warn = [this, &Context, Out](const FString& Message)
	{
		Context.Warning(FString::Printf(TEXT("DragonBoneNaming: %s"), *Message), this, Out);
	};

	FDataflowSkeleton Output;
	if (DataflowSkeletonNodes::BoneNaming::RunHubbedPlan(Params, InSkeleton, Output, Diag))
	{
		DataflowSkeletonNodes::DumpNamedSkeleton(TEXT("DragonBoneNaming"), Output);
	}

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}

FMultiLeggedBoneNamingDataflowNode::FMultiLeggedBoneNamingDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&SkeletonIn);
	RegisterOutputConnection(&SkeletonOut);
}

void FMultiLeggedBoneNamingDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& InSkeleton =
		GetValue(Context, &SkeletonIn);

	DataflowSkeletonNodes::BoneNaming::FSegmentedSpinePlanParams Params;
	Params.bReverseSpineDirection = bReverseSpineDirection;
	Params.MaxJointsPerChain      = MaxJointsPerLeg;

	FDataflowSkeleton Output;
	if (DataflowSkeletonNodes::BoneNaming::RunSegmentedSpinePlan(Params, InSkeleton, Output))
	{
		DataflowSkeletonNodes::DumpNamedSkeleton(TEXT("MultiLeggedBoneNaming"), Output);
	}

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}

FRadialLimbBoneNamingDataflowNode::FRadialLimbBoneNamingDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&SkeletonIn);
	RegisterOutputConnection(&SkeletonOut);

	// Default joint names. A default member initializer would apply equally (USTRUCTs honor them,
	// as FQuadrupedBoneNamingDataflowNode's do); assigning here is a style choice, not a requirement.
	LimbJointNames = { TEXT("thigh"), TEXT("calf"), TEXT("foot"), TEXT("ball"), TEXT("toe") };
}

void FRadialLimbBoneNamingDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& InSkeleton =
		GetValue(Context, &SkeletonIn);

	DataflowSkeletonNodes::BoneNaming::FRadialLimbPlanParams Params;
	Params.LateralThreshold   = LateralThreshold;
	Params.MaxJointsPerChain  = MaxJointsPerLimb;
	Params.bEvenlySpaceJoints = bEvenlySpaceJoints;
	Params.MaxBodyJoints      = MaxBodyJoints;
	Params.bRerootAtBodyHub   = bRerootAtBodyHub;
	Params.LimbJointNames     = LimbJointNames;

	FDataflowSkeleton Output;
	if (DataflowSkeletonNodes::BoneNaming::RunRadialLimbPlan(Params, InSkeleton, Output))
	{
		DataflowSkeletonNodes::DumpNamedSkeleton(TEXT("RadialLimbBoneNaming"), Output);
	}

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}

FSegmentedBodyBoneNamingDataflowNode::FSegmentedBodyBoneNamingDataflowNode(
	const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&SkeletonIn);
	RegisterOutputConnection(&SkeletonOut);
}

void FSegmentedBodyBoneNamingDataflowNode::Evaluate(
	UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const FDataflowSkeleton& InSkeleton =
		GetValue(Context, &SkeletonIn);

	DataflowSkeletonNodes::BoneNaming::FSegmentedBodyPlanParams Params;
	Params.NumLegJoints     = NumLegJoints;
	Params.LateralThreshold = LateralThreshold;
	Params.bFlipBodyAxis    = bFlipBodyAxis;

	FDataflowSkeleton Output;
	if (DataflowSkeletonNodes::BoneNaming::RunSegmentedBodyPlan(Params, InSkeleton, Output))
	{
		DataflowSkeletonNodes::DumpNamedSkeleton(TEXT("SegmentedBodyBoneNaming"), Output);
	}

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}
