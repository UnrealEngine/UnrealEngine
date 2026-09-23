// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFUseExternalPoseNode.h"

#include "Engine/SkeletalMesh.h"
#include "Graph/AnimNext_LODPose.h"
#include "Graph/UAFSystemOutputComponent.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UAF/ValueRuntime/IVirtualValueBundle.h"
#include "UAFAssetInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFUseExternalPoseNode)

namespace UE::UAF
{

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

	NodeDesc = &InData;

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
	ExternalPoseOp.CachedPoseSnapshot = nullptr;
	ExternalPoseOp.CachedLODPose = nullptr;
	ExternalPoseOp.TargetRefPose = nullptr;
	SourceRefPose = nullptr;

	FUAFAssetInstance* VariablesOwner = Context.GetVariablesOwner();
	if (!VariablesOwner)
	{
		return;
	}

	if (const FUAFRetargetMethodDesc* MethodDesc = NodeDesc->RetargetMethod.GetPtr())
	{
		// A variable-bound method may not have resolved at construction, retry creation every
		// update. Still before this frame's PostUpdate, so SetPostAnimOp inside
		// ApplyRetargetMethodOp is legal
		if (!RetargetMethodOp.IsValid())
		{
			ApplyRetargetMethodOp(MethodDesc->CreateOp(&SourceRefPose));
		}

		// Resolve the method's variable bindings, variable access is update-phase only
		if (RetargetMethodOp.IsValid())
		{
			MethodDesc->EvaluateVariableBindings(Context, RetargetMethodOp.Get());
		}
	}

	if (NodeDesc->InputPose.IsNone())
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

	// Cache the input pose here, variable access is update-phase only.
	FUAFValueBundle InputBundle;
	if (VariablesOwner->GetVariable<FUAFValueBundle>(NodeDesc->InputPose, InputBundle) == EPropertyBagResult::Success)
	{
		if (const IVirtualValueBundle* Impl = InputBundle.GetImpl())
		{
			// Concrete values are validated against the active schema during evaluation.
			// Providers without a value bundle still use the legacy LOD pose path.
			if (const FPoseValueBundleSnapshot* PoseSnapshot = Impl->GetValueBundleSnapshot())
			{
				ExternalPoseOp.CachedPoseSnapshot = PoseSnapshot;
			}
			else if (const FAnimNextGraphLODPose* LODPose = Impl->GetLODPose())
			{
				if (LODPose->LODPose.IsValid())
				{
					ExternalPoseOp.CachedLODPose = LODPose;
				}
			}
		}
	}

	// Retargeting (when enabled) works against the source skeleton's bind pose
	if (ExternalPoseOp.CachedLODPose != nullptr)
	{
		SourceRefPose = ExternalPoseOp.CachedLODPose->LODPose.RefPose;
	}
}

#if UAF_TRACE_ENABLED
FString FUAFUseExternalPoseNode::GetDebugName() const
{
	return FString::Printf(TEXT("UseExternalPose: %s"), *NodeDesc->InputPose.GetName().ToString());
}

UStruct* FUAFUseExternalPoseNode::GetDebugStruct() const
{
	return FUAFUseExternalPoseNodeDesc::StaticStruct();
}
#endif

} // namespace UE::UAF
