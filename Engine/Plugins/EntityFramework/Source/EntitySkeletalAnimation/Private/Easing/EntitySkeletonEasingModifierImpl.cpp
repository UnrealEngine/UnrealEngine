// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySkeletonEasingModifierImpl.h"

#include "Entity.h"
#include "EntityEasingModifier.h"
#include "EntityModifiersUtils.h"
#include "EntitySkeletalAnimation.h"
#include "EntitySkeleton.h"
#include "Mass/ExecutionContext.h"
#include "Mass/MassUtils.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "VerseModifierStack.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/UAFAssetData.h"
#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/UAFUseExternalPoseNode.h"
#include "UAF/AnimNodes/UAFTwoWayBlendNode.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Module/ModuleTaskContext.h"
#include "Module/UAFWeakSystemReference.h"

TNotNull<UClass*> UEntitySkeletonEasingModifierImpl::GetModifierType() const
{
	return verse::easing_modifier::StaticClass();
}

TNotNull<UStruct*> UEntitySkeletonEasingModifierImpl::GetValueType() const
{
	return verse::skeleton::StaticClass();
}

void UEntitySkeletonEasingModifierImpl::OnRelevantWith(TInterfaceInstance<verse::modifier> InModifier, TNotNull<IEntityModifierRelevancyTarget*> InTarget) const
{
	UEntitySkeletonModifierStackImpl* StackImpl = Cast<UEntitySkeletonModifierStackImpl>(InTarget);
	FMeshEntityComponentImpl_Skinned* MeshImpl = StackImpl ? StackImpl->GetMeshImpl() : nullptr;
	if (MeshImpl)
	{
		EnsureUAFDataPresent(InModifier, MeshImpl);
	}
}

void UEntitySkeletonEasingModifierImpl::OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const
{
}

void UEntitySkeletonEasingModifierImpl::OnModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const
{
}

void UEntitySkeletonEasingModifierImpl::EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl) const
{
	using namespace UE::UAF;
	using namespace verse::Modifiers;
	
	TNonNullPtr<verse::easing_modifier> EasingModifier = CastChecked<verse::easing_modifier>(InModifier.GetObject().Get());

	// The easing graph + UAF fragment hang off the easing modifier's own Mass entity (created in
	// TryCreateModifier). If creation hasn't happened yet, contribute nothing - the next poll retries.
	if (!EasingModifier->GetMassEntityHandle().IsValid())
	{
		return;
	}

	// Ensure the eased target is replicated
	if (!EasingModifier->Target.Get().GetObject().IsInitialized())
	{
		return;
	}

	// Ensure the eased target's system exists
	TInterfaceInstance<verse::modifier> TargetModifier = EasingModifier->Target.Get();
	const IEntitySkeletonModifierImplInterface* TargetSkeletonModifierImpl = verse::skeletal_animation::GetImplForModifier(TargetModifier);
	if (ensure(TargetSkeletonModifierImpl))
	{
		TargetSkeletonModifierImpl->EnsureUAFDataPresent(TargetModifier, InMeshImpl);
	}

	const FEntitySkeletonModifierSystemFragment* TargetSystemFragment = GetMassFragmentFor<FEntitySkeletonModifierSystemFragment>(TargetModifier);
	if (TargetSystemFragment == nullptr || !TargetSystemFragment->IsValid())
	{
		return;
	}

	// Dont create our system fragment twice
	FEntitySkeletonModifierSystemFragment* SystemFragmentPtr = GetMassFragmentFor<FEntitySkeletonModifierSystemFragment>(EasingModifier.Get());
	if (SystemFragmentPtr != nullptr)
	{
		return;
	}

	TArray<FConstStructView, TInlineAllocator<1>> Fragments;
	FEntitySkeletonModifierSystemFragment SystemFragment;
	Fragments.Add(FConstStructView::Make(SystemFragment));
	verse::Easing::MassUtils::AddFragmentListToEntity(EasingModifier, EasingModifier->GetMassEntityHandle(), Fragments);

	// We have to create the system AFTER the fragment has been installed on the mass entity, as fragments are copied-in to the entity (and system refs
	// are move-only)
	SystemFragmentPtr = GetMassFragmentFor<FEntitySkeletonModifierSystemFragment>(EasingModifier.Get());
	if (ensure(SystemFragmentPtr))
	{
		if (SystemFragmentPtr->IsValid())
		{
			return;
		}

		// The easing entry is always a two-way blend of the incoming pose with the target's output (read via the
		// BlendTargetPose variable), driven by the eased Weight. The target runs as its own system on its own fragment, so
		// the host is identical regardless of target type.
		TInstancedStruct<FUAFAnimNodeDesc> BlendTargetNode = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFUseExternalPoseNodeDesc>();
		BlendTargetNode.GetMutable<FUAFUseExternalPoseNodeDesc>().InputPose = FUAFRunAnimNodeData::GetBlendTargetPoseVariableReference();

		// Build the easing blend node: a two-way blend cross-fading the input pose (InputA) with InTargetNode (InputB),
		// driven by the Weight variable. The caller wraps it in the appropriate entry-system asset.
		auto MakeEasingBlendNode = [](const UE::UAF::FUAFAnimNodeDescEx& InTargetNode)
		{
			TInstancedStruct<FUAFAnimNodeDesc> InputPoseNode = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFUseExternalPoseNodeDesc>();
			InputPoseNode.GetMutable<FUAFUseExternalPoseNodeDesc>().InputPose = FUAFRunAnimNodeData::GetInputPoseVariableReference();

			TInstancedStruct<FUAFAnimNodeDesc> BlendNode = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFTwoWayBlendDesc>();
			FUAFTwoWayBlendDesc& Blend = BlendNode.GetMutable<FUAFTwoWayBlendDesc>();
			Blend.InputA = FUAFAnimNodeDescEx::Make(InputPoseNode, {});
			Blend.InputB = InTargetNode;

			// The constant 0.0 is the fallback (source fully shown) used until the Weight variable is driven.
			Blend.Alpha.SetConstantValue(0.0f);
			FUAFPropertyBinding WeightBinding;
			WeightBinding.SourceType = EUAFBindingSourceType::Variable;
			WeightBinding.SourceVariable = FUAFRunAnimNodeData::GetWeightVariableReference();
			Blend.Alpha.SetBinding(WeightBinding);

			return FUAFAnimNodeDescEx::Make(BlendNode, {});
		};

		TInstancedStruct<FUAFSystemFactoryAsset> SystemFactoryAsset = TInstancedStruct<FUAFSystemFactoryAsset>::Make<FUAFSystemFactoryAsset_AnimNode>(
			MakeEasingBlendNode(FUAFAnimNodeDescEx::Make(BlendTargetNode, {})), NAME_None);

		SystemFragmentPtr->CreateSystem(InModifier, SystemFactoryAsset, InMeshImpl);
		
		// Wire the host to read the target's output (BlendTargetPose) and tick after it
		const FUAFWeakSystemReference TargetRef(TargetSystemFragment->System);
		const FAnimNextVariableReference BlendTargetVariable = FUAFRunAnimNodeData::GetBlendTargetPoseVariableReference();
		FUAFWeakSystemReference(SystemFragmentPtr->System).QueueTask([BlendTargetVariable, TargetRef](const FModuleTaskContext& InContext)
		{
			InContext.AccessVariable<FUAFValueBundle>(BlendTargetVariable, [TargetRef](FUAFValueBundle& InPose)
			{
				InPose.SetAsSystemOutput(TargetRef);
			});
		});

		SystemFragmentPtr->RunInitialTickInEditor();

		// Add static target prerequisite - this doesnt vary based on the containing stack 
		SystemFragmentPtr->AddStaticPrePhysicsPrerequisite(TargetRef);
	}
}

void UEntitySkeletonEasingModifierImpl::OnAttachInput(TInterfaceInstance<verse::modifier> InModifier, FUAFWeakSystemReference InPrerequisiteSystem) const
{
	// Default: wire the blend host's incoming pose + its below prerequisite.
	IEntitySkeletonModifierImplInterface::OnAttachInput(InModifier, InPrerequisiteSystem);

	// Feed the same incoming pose to the target sub-entry so it operates on the pose beneath the easing entry, and tick
	// the below entry before it. Resulting same-frame order: below -> target -> host (no lag).
	TNonNullPtr<verse::easing_modifier> EasingModifier = CastChecked<verse::easing_modifier>(InModifier.GetObject().Get());
	TInterfaceInstance<verse::modifier> Target = EasingModifier->Target.Get();
	if (const IEntitySkeletonModifierImplInterface* TargetImpl = verse::skeletal_animation::GetImplForModifier(Target))
	{
		TargetImpl->OnAttachInput(Target, InPrerequisiteSystem);
	}
}

void UEntitySkeletonEasingModifierImpl::OnDetachInput(TInterfaceInstance<verse::modifier> InModifier) const
{
	// Detach the target sub-entry's dependency first (while its PrerequisiteSystem still records it), then the
	// default removes the host's dependency.
	TNonNullPtr<verse::easing_modifier> EasingModifier = CastChecked<verse::easing_modifier>(InModifier.GetObject().Get());
	TInterfaceInstance<verse::modifier> Target = EasingModifier->Target.Get();
	if (const IEntitySkeletonModifierImplInterface* TargetImpl = verse::skeletal_animation::GetImplForModifier(Target))
	{
		TargetImpl->OnDetachInput(Target);
	}

	IEntitySkeletonModifierImplInterface::OnDetachInput(InModifier);
}
