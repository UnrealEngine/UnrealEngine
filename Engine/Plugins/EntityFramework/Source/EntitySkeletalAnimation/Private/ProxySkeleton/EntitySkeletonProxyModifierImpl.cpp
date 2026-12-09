// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySkeletonProxyModifierImpl.h"

#include "Entity.h"
#include "EntityModifiersUtils.h"
#include "EntitySkeletalAnimation.h"
#include "EntitySkeleton.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl_Skinned.h"
#include "SkeletalAnimationRetargetMethod.h"
#include "SceneGraph.has_skeletal_animation.gen.h"
#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Mass/MassUtils.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/UAFAssetData.h"
#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/UAFUseExternalPoseNode.h"

TNotNull<UClass*> UEntitySkeletonProxyModifierImpl::GetModifierType() const
{
	return verse::proxy_skeleton_modifier::StaticClass();
}

TNotNull<UStruct*> UEntitySkeletonProxyModifierImpl::GetValueType() const
{
	return verse::skeleton::StaticClass();
}

void UEntitySkeletonProxyModifierImpl::OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::proxy_skeleton_modifier> ProxySkeleton = CastChecked<verse::proxy_skeleton_modifier>(InModifier.GetObject().Get());

	// The Mass entity is the lifetime cell for this modifier's UAF system.
	FEntitySkeletonModifierSystemFragment SystemFragment;
	ProxySkeleton->SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(InModifier.GetObject(),
	{
		FConstStructView::Make(SystemFragment),
	}));
}

void UEntitySkeletonProxyModifierImpl::OnModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::proxy_skeleton_modifier> ProxySkeleton = CastChecked<verse::proxy_skeleton_modifier>(InModifier.GetObject().Get());
	verse::Easing::MassUtils::DestroyEntity(ProxySkeleton, ProxySkeleton->GetMassEntityHandle());
	ProxySkeleton->SetMassEntityHandle(FMassEntityHandle());
}

void UEntitySkeletonProxyModifierImpl::EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl) const
{
	using namespace UE::UAF;
	using namespace verse::Modifiers;

	FEntitySkeletonModifierSystemFragment* SystemFragment = GetMassFragmentFor<FEntitySkeletonModifierSystemFragment>(InModifier);
	if (SystemFragment == nullptr)
	{
		return;
	}

	TNonNullPtr<verse::proxy_skeleton_modifier> ProxySkeleton = CastChecked<verse::proxy_skeleton_modifier>(InModifier.GetObject().Get());

	if (!SystemFragment->IsValid())
	{
		// Passthrough system: republishes whatever InputPose points at. RefreshInputPose below
		// redirects that to the source stack's output (ref pose while unresolved).
		TInstancedStruct<FUAFAnimNodeDesc> InputPoseNode = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFUseExternalPoseNodeDesc>();
		FUAFUseExternalPoseNodeDesc& InputDesc = InputPoseNode.GetMutable<FUAFUseExternalPoseNodeDesc>();
		InputDesc.InputPose = FUAFRunAnimNodeData::GetInputPoseVariableReference();

		// Bake the authored retarget method into the node desc. Unset means plain remapping.
		if (const TOptional<TNonNullPtr<verse::skeletal_animation_retarget_method>> MethodOpt = ProxySkeleton->RetargetMethod.Get(); MethodOpt.IsSet())
		{
			InputDesc.RetargetMethod = MethodOpt.GetValue()->CreateMethodDesc();
		}

		TInstancedStruct<FUAFSystemFactoryAsset> SystemFactoryAsset = TInstancedStruct<FUAFSystemFactoryAsset>::Make<FUAFSystemFactoryAsset_AnimNode>(FUAFAnimNodeDescEx::Make(InputPoseNode, {}), NAME_None);
		SystemFragment->CreateSystem(InModifier, SystemFactoryAsset, InMeshImpl);
		SystemFragment->RunInitialTickInEditor();
	}

	// The only hook that runs every reconcile regardless of stack position, so the source is wired here.
	RefreshInputPose(InModifier, *SystemFragment);
}

FUAFWeakSystemReference UEntitySkeletonProxyModifierImpl::ResolveSourceRenderSystem(TNonNullPtr<verse::proxy_skeleton_modifier> InProxySkeleton)
{
	// Unset source means no skeletal animation to follow (ref pose)
	const TOptional<TNonNullPtr<verse::entity>> SourceEntityOpt = InProxySkeleton->SourceEntity.Get();
	if (!SourceEntityOpt.IsSet())
	{
		return FUAFWeakSystemReference();
	}

	// SourceEntity -> mesh_component -> has_skeletal_animation stack
	verse::mesh_component* MeshComponent = SourceEntityOpt.GetValue()->GetComponentByType<verse::mesh_component>();
	if (MeshComponent == nullptr)
	{
		return FUAFWeakSystemReference();
	}

	// Bare mesh_components have no stack to follow, and TInterfaceInstance check()s the interface
	if (!MeshComponent->GetClass()->ImplementsInterface(verse::has_skeletal_animation::StaticClass()))
	{
		return FUAFWeakSystemReference();
	}

	TInterfaceInstance<verse::has_skeletal_animation> HasSkeletalAnimation(MeshComponent);
	const TIfNoRuntimeError<TNonNullPtr<verse::modifier_stack>> StackResult = HasSkeletalAnimation->GetSkeletalAnimation(verse::FExecutionContext::GetActiveContext());
	if (StackResult.GetNativeCallResult() != EVerseNativeCallResult::Valid)
	{
		return FUAFWeakSystemReference();
	}

	// Self-reference guard, and only a skeleton stack exposes a render-output system
	verse::modifier_stack* SourceStack = StackResult.GetValue();
	if (SourceStack == InProxySkeleton->GetTypedOuter<verse::modifier_stack>()
		|| SourceStack->GetImplClass() != UEntitySkeletonModifierStackImpl::StaticClass())
	{
		return FUAFWeakSystemReference();
	}

	// The top entry's system is the source's final composited pose
	return SourceStack->GetImplChecked<UEntitySkeletonModifierStackImpl>()->GetRenderOutputSystemRef();
}

void UEntitySkeletonProxyModifierImpl::OnAttachInput(TInterfaceInstance<verse::modifier> InModifier, FUAFWeakSystemReference InPrerequisiteSystem) const
{
	// Intentional no-op. The base implementation would overwrite the source wiring with the entry below.
}

void UEntitySkeletonProxyModifierImpl::OnDetachInput(TInterfaceInstance<verse::modifier> InModifier) const
{
	// Intentional no-op, symmetric with OnAttachInput. The base implementation would stomp the source wiring.
}

void UEntitySkeletonProxyModifierImpl::RefreshInputPose(TInterfaceInstance<verse::modifier> InModifier, FEntitySkeletonModifierSystemFragment& SystemFragment)
{
	using namespace UE::UAF;

	TNonNullPtr<verse::proxy_skeleton_modifier> ProxySkeleton = CastChecked<verse::proxy_skeleton_modifier>(InModifier.GetObject().Get());
	const FUAFWeakSystemReference SourceRef = ResolveSourceRenderSystem(ProxySkeleton);

	if (SystemFragment.DynamicPrerequisiteSystem.IsValid())
	{
		SystemFragment.RemoveDynamicPrePhysicsPrerequisite();
	}

	const FAnimNextVariableReference InputPoseRef = FUAFRunAnimNodeData::GetInputPoseVariableReference();
	FUAFWeakSystemReference(SystemFragment.System).QueueTask([InputPoseRef, SourceRef](const FModuleTaskContext& InContext)
	{
		FUAFValueBundle InputBundle;
		if (SourceRef.IsValid())
		{
			InputBundle.SetAsSystemOutput(SourceRef);
		}
		else
		{
			InputBundle.SetAsRefPose();
		}

		InContext.AccessVariable<FUAFValueBundle>(InputPoseRef, [&InputBundle](FUAFValueBundle& InVariableBundle)
		{
			InVariableBundle = InputBundle;
		});
	});

	// Tick after the source so this frame's read isn't stale.
	if (SourceRef.IsValid())
	{
		SystemFragment.AddDynamicPrePhysicsPrerequisite(SourceRef);
	}
}
