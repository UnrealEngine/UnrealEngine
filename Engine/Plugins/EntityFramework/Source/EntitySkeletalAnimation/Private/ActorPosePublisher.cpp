// Copyright Epic Games, Inc. All Rights Reserved.

#include "ActorPosePublisher.h"

#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ISystemOutputAdapter.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl_Skinned.h"
#include "Module/AnimNextModuleInitMethod.h"
#include "Module/ModuleTaskContext.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "Module/SystemDependency.h"
#include "Module/SystemReference.h"
#include "Module/UAFWeakSystemReference.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/UAFUseExternalPoseNode.h"
#include "UAF/UAFAssetData.h"
#include "UAF/ValueRuntime/ValueBundle.h"
#include "UAF/ValueRuntime/ValueBundleComponentOutput.h"
#include "Variables/UAFInputVariableContext.h"

namespace
{

FMeshEntityComponentImpl_Skinned* GetSkinnedImpl(verse::mesh_component* InMesh)
{
	return InMesh != nullptr ? static_cast<FMeshEntityComponentImpl_Skinned*>(InMesh->GetSkinnedMeshComponentInterface()) : nullptr;
}

}

namespace UE::EntitySkeletalAnimation
{

TUniquePtr<FActorPosePublisher> FActorPosePublisher::TryCreate(TNonNullPtr<USkeletalMeshComponent> InSourceMesh, TNonNullPtr<verse::mesh_component> InTargetMesh)
{
	using namespace UE::UAF;

	// The skinned impl appears only once the target's mesh asset resolves. The owner retries until it does.
	FMeshEntityComponentImpl_Skinned* TargetImpl = GetSkinnedImpl(InTargetMesh.Get());
	if (TargetImpl == nullptr)
	{
		return nullptr;
	}

	// Passthrough system: it republishes whatever InputPose points at, which the task below aims at the source mesh.
	TInstancedStruct<FUAFAnimNodeDesc> InputPoseNode = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFUseExternalPoseNodeDesc>();
	InputPoseNode.GetMutable<FUAFUseExternalPoseNodeDesc>().InputPose = FUAFRunAnimNodeData::GetInputPoseVariableReference();

	TInstancedStruct<FUAFSystemFactoryAsset> SystemFactoryAsset = TInstancedStruct<FUAFSystemFactoryAsset>::Make<FUAFSystemFactoryAsset_AnimNode>(FUAFAnimNodeDescEx::Make(InputPoseNode, {}), NAME_None);

	// FSystemReference requires its host to own the root input variable context one level above the system.
	// No FUAFEntityMeshReferenceModuleComponent is injected: its only consumer is entity movement trajectory
	// support, which a passthrough graph has no use for.
	TSharedRef<FUAFInputVariableContext> InputVariableContext = FUAFInputVariableContext::Create();
	FSystemReference System(SystemFactoryAsset, InSourceMesh.Get(), EAnimNextModuleInitMethod::InitializeAndPauseInEditor, InputVariableContext);
	if (!System.IsValid())
	{
		return nullptr;
	}

	// Constructed only past the fallible steps, so the destructor never has a half-built publisher to unwind.
	TUniquePtr<FActorPosePublisher> Publisher = TUniquePtr<FActorPosePublisher>(new FActorPosePublisher());
	Publisher->SourceMesh = InSourceMesh.Get();
	Publisher->TargetMesh = InTargetMesh.Get();
	Publisher->InputVariableContext = InputVariableContext;
	Publisher->System = MoveTemp(System);

	Publisher->System.BindOutputToAdapter(*TargetImpl);

	// One-time wiring, not a per-frame push: the bundle holds the source mesh weakly and rescrapes it on every read.
	const FAnimNextVariableReference InputPoseRef = FUAFRunAnimNodeData::GetInputPoseVariableReference();
	Publisher->System.QueueTask([InputPoseRef, WeakSourceMesh = Publisher->SourceMesh](const FModuleTaskContext& InContext)
	{
		// The task runs after creation, so the source can die in between. A source that did leaves the bundle
		// empty, which reads as no pose just like the old null-component bundle.
		FUAFValueBundle InputBundle;
		if (USkeletalMeshComponent* Source = WeakSourceMesh.Get())
		{
			SetValueBundleAsComponentOutput(InputBundle, Source);
		}

		InContext.AccessVariable<FUAFValueBundle>(InputPoseRef, [&InputBundle](FUAFValueBundle& InVariableBundle)
		{
			InVariableBundle = InputBundle;
		});
	});

	// A raw tick edge is a completed-pose guarantee: the source tick's completion handle fences its parallel anim
	// evaluation.
	Publisher->System.AddDependency(InSourceMesh.Get(), InSourceMesh->PrimaryComponentTick, FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName, ESystemDependency::Prerequisite);

	TargetImpl->ExternalRenderOutputSystemRef = FUAFWeakSystemReference(Publisher->System);

	return Publisher;
}

FActorPosePublisher::~FActorPosePublisher()
{
	// Only clear the target's read binding if it is still ours: the target may already have been rebound by a
	// newer publisher before this one is destroyed.
	if (FMeshEntityComponentImpl_Skinned* TargetImpl = GetSkinnedImpl(TargetMesh.Get()); TargetImpl != nullptr && TargetImpl->ExternalRenderOutputSystemRef == FUAFWeakSystemReference(System))
	{
		TargetImpl->ExternalRenderOutputSystemRef = FUAFWeakSystemReference();
	}

	// If the source mesh is gone, its tick function and the edge are gone with it. Nothing to unhook.
	if (USkeletalMeshComponent* Source = SourceMesh.Get())
	{
		System.RemoveDependency(Source, Source->PrimaryComponentTick, FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName, UE::UAF::ESystemDependency::Prerequisite);
	}

	System.Reset();
}

bool FActorPosePublisher::IsValid() const
{
	return System.IsValid();
}

#if WITH_EDITOR
void FActorPosePublisher::RunInitialTickInEditor() const
{
	System.RunInitialTickInEditor();
}
#endif

}
