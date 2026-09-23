// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOps/UAFUseExternalPoseAnimOp.h"

#include "Graph/AnimNext_LODPose.h"
#include "RemapPoseDataPool.h"
#include "UAF/ValueRuntime/PoseValueBundleSnapshot.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/ValueRuntime/InteropUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFUseExternalPoseAnimOp)

namespace UE::UAF
{

void FUAFUseExternalPoseAnimOp::ConvertLODPoseToValueBundle(
	const FAnimNextGraphLODPose& InputPose,
	const TReferencePose<FDefaultAllocator, FDefaultSetAllocator>* TargetRefPose,
	FPoseValueBundleStack& OutValueBundle)
{
	const FLODPoseHeap& SourcePose = InputPose.LODPose;
	const FReferencePose* SourceRefPose = SourcePose.RefPose;

	// Determine if we need to remap between different skeletons
	const bool bNeedsRemap = SourceRefPose != nullptr && TargetRefPose != nullptr
		&& FRemapPoseDataPool::NeedsRemapping(*SourceRefPose, *TargetRefPose);

	const FLODPoseHeap* PoseToConvert = &SourcePose;
	FLODPoseHeap RemappedPose;

	if (bNeedsRemap)
	{
		const FRemapPoseData& RemapData = FRemapPoseDataPool::Get().GetRemapData(*SourceRefPose, *TargetRefPose);
		RemapData.RemapPose(SourcePose, RemappedPose);
		PoseToConvert = &RemappedPose;
	}

	OutValueBundle.InitWithValueSpace(FValueSpace(EValueSpaceType::Local));
	FPoseValueBundle& Pose = FPoseValueBundle::From(OutValueBundle);

	ConvertBones(*PoseToConvert, Pose);
	ConvertCurves(InputPose.Curves, Pose);
}

FUAFUseExternalPoseAnimOp::FUAFUseExternalPoseAnimOp()
	: FUAFAnimOp(0, 1)
{
	InitializeAs<FUAFUseExternalPoseAnimOp>();
}

void FUAFUseExternalPoseAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
{
	const FNamedSetSchema& NamedSet = Evaluator.GetActiveEvaluationContext().GetNamedSet();

	// Captured pose path, GetPose reports empty if it was captured against another schema, which
	// falls through to the reference pose below
	if (CachedPoseSnapshot != nullptr)
	{
		const FPoseValueBundle* CapturedPose = CachedPoseSnapshot->GetPose(NamedSet.GetAttributeSchema());
		if (CapturedPose && !CapturedPose->IsEmpty())
		{
			Evaluator.GetEvaluationStack().Push(UE::UAF::FPoseValueBundleCoWRef::MakeImmutable(CapturedPose));
			return;
		}
	}

	// LODPose path, remap if needed, then convert into a FValueBundle
	if (CachedLODPose && CachedLODPose->LODPose.IsValid())
	{
		FPoseValueBundleStack OutValueBundle(NamedSet);
		ConvertLODPoseToValueBundle(*CachedLODPose, TargetRefPose, OutValueBundle);
		Evaluator.GetEvaluationStack().Push(UE::UAF::FPoseValueBundleCoWRef::MakeFrom(MoveTemp(OutValueBundle)));
		return;
	}

	// Fallback, push an empty bundle (reference pose)
	FPoseValueBundleStack EmptyBundle(NamedSet);
	Evaluator.GetEvaluationStack().Push(UE::UAF::FPoseValueBundleCoWRef::MakeFrom(MoveTemp(EmptyBundle)));
}

} // namespace UE::UAF
