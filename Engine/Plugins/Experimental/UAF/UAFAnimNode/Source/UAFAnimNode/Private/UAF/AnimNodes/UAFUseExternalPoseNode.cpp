// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFUseExternalPoseNode.h"

#include "Engine/SkeletalMesh.h"
#include "Graph/AnimNext_LODPose.h"
#include "Graph/UAFSystemOutputComponent.h"
#include "Module/AnimNextModuleInstance.h"
#include "RemapPoseDataPool.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/InteropUtils.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UAF/ValueRuntime/IVirtualValueBundle.h"
#include "UAFAssetInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFUseExternalPoseNode)

namespace UE::UAF
{

// ---------------------------------------------------------------------------
// FUAFUseExternalPoseAnimOp
// ---------------------------------------------------------------------------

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
	const FAttributeNamedSetPtr& NamedSet = Evaluator.GetActiveEvaluationContext().GetNamedSet();

	// Direct FValueBundle path, push an immutable reference, CoW handles copying if needed
	// TODO: Verify this path once the system output is an actual value bundle.
	if (CachedBundle && !CachedBundle->IsEmpty())
	{
		Evaluator.GetEvaluationStack().Push(UE::UAF::FPoseValueBundleCoWRef::MakeImmutable(static_cast<const FPoseValueBundle*>(CachedBundle)));
		return;
	}

	// LODPose path, remap if needed, then convert into a FValueBundle
	if (CachedLODPose && CachedLODPose->LODPose.IsValid() && NamedSet)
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

// ---------------------------------------------------------------------------
// FUAFUseExternalPoseNodeDesc
// ---------------------------------------------------------------------------

FUAFAnimNodePtr FUAFUseExternalPoseNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return MakeAnimNode<FUAFUseExternalPoseNode>(Context, *this);
}

// ---------------------------------------------------------------------------
// FUAFUseExternalPoseNode
// ---------------------------------------------------------------------------

FUAFUseExternalPoseNode::FUAFUseExternalPoseNode(FUAFAnimGraphUpdateContext& Context, const FUAFUseExternalPoseNodeDesc& InData)
	: FUAFAnimNode(Context)
{
	InitializeAs<FUAFUseExternalPoseNode>(Context);

	VariableReference = InData.InputPose;

	ExternalPoseOp.SetDebugOwner(this);

	// A single method authored on the node, an unset method means plain remapping
	TUniquePtr<FUAFAnimOp> InitialRetargetOp;
	if (const FUAFRetargetMethodDesc* MethodDesc = InData.RetargetMethod.GetPtr())
	{
		InitialRetargetOp = MethodDesc->CreateOp(&SourceRefPose);
	}

	// A null op selects the plain remapping path
	ApplyRetargetMethodOp(MoveTemp(InitialRetargetOp));
}

void FUAFUseExternalPoseNode::ApplyRetargetMethodOp(TUniquePtr<FUAFAnimOp>&& Op)
{
	RetargetMethodOp = MoveTemp(Op);

	if (RetargetMethodOp.IsValid())
	{
		// Chain the method op behind the input op
		RetargetMethodOp->SetDebugOwner(this);
		PostAnimOps.Reset();
		PostAnimOps.Add(&ExternalPoseOp);
		PostAnimOps.Add(RetargetMethodOp.Get());
		PostAnimOpsView = FUAFAnimOpArrayView::Make(PostAnimOps);
		SetPostAnimOp(&PostAnimOpsView);
	}
	else
	{
		SetPostAnimOp(&ExternalPoseOp);
	}
}

void FUAFUseExternalPoseNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	// Clear cached pointers each frame, only valid for one evaluation cycle
	ExternalPoseOp.CachedBundle = nullptr;
	ExternalPoseOp.CachedLODPose = nullptr;
	ExternalPoseOp.TargetRefPose = nullptr;
	SourceRefPose = nullptr;

	FUAFAssetInstance* VariablesOwner = Context.GetVariablesOwner();
	if (!VariablesOwner || VariableReference.IsNone())
	{
		return;
	}

	// Cache the target reference pose from the module's output component.
	// Used during EvaluateValues to remap bones if the source and target skeletons differ.
	if (FAnimNextModuleInstance* ModuleInstance = VariablesOwner->GetRootInstance())
	{
		if (const FUAFSystemOutputComponent* OutputComponent = ModuleInstance->TryGetComponent<FUAFSystemOutputComponent>())
		{
			const FAnimNextGraphReferencePose& GraphRefPose = OutputComponent->GetRefPose();
			if (GraphRefPose.ReferencePose.IsValid())
			{
				ExternalPoseOp.TargetRefPose = &GraphRefPose.ReferencePose.GetRef<TReferencePose<FDefaultAllocator, FDefaultSetAllocator>>();
			}
		}
	}

	// Read the FUAFValueBundle variable and cache whichever representation is available.
	// This must happen during PreUpdate because variable access is only available
	// during the update phase, not during the evaluation phase.
	VariablesOwner->AccessVariable<FUAFValueBundle>(VariableReference, [this](const FUAFValueBundle& InValueBundle)
	{
		if (const IVirtualValueBundle* Impl = InValueBundle.GetImpl())
		{
			// Try the direct FValueBundle path first (new attribute runtime)
			if (const FValueBundleHeap* ValueBundle = Impl->GetValueBundle())
			{
				if (!ValueBundle->IsEmpty())
				{
					ExternalPoseOp.CachedBundle = ValueBundle;
					return;
				}
			}

			// Fall back to the LODPose path (old pose system)
			if (const FAnimNextGraphLODPose* LODPose = Impl->GetLODPose())
			{
				if (LODPose->LODPose.IsValid())
				{
					ExternalPoseOp.CachedLODPose = LODPose;
				}
			}
		}
	});

	// Retargeting (when enabled) works against the source skeleton's bind pose
	if (ExternalPoseOp.CachedLODPose != nullptr)
	{
		SourceRefPose = ExternalPoseOp.CachedLODPose->LODPose.RefPose;
	}
}

#if UAF_TRACE_ENABLED
FString FUAFUseExternalPoseNode::GetDebugName() const
{
	return FString::Printf(TEXT("UseExternalPose: %s"), *VariableReference.GetName().ToString());
}

UStruct* FUAFUseExternalPoseNode::GetDebugStruct() const
{
	return FUAFUseExternalPoseNodeDesc::StaticStruct();
}
#endif

} // namespace UE::UAF
