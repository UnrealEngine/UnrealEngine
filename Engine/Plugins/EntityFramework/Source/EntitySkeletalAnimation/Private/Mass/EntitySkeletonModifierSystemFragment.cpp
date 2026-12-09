// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySkeletonModifierSystemFragment.h"

#include "EntityMeshReferenceModuleComponent.h"
#include "EntitySkeletalAnimation.h"
#include "EntityWorldTransformModuleComponent.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl_Skinned.h"
#include "Graph/UAFIncomingPoseComponent.h"
#include "Module/ModuleTaskContext.h"
#include "Module/AnimNextModuleInitMethod.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/UAFAssetData.h"
#include "UAF/ValueRuntime/ValueBundle.h"

FUAFWeakSystemReference FEntitySkeletonModifierSystemFragment::CreateSystem(TInterfaceInstance<verse::modifier> InModifier, const TInstancedStruct<FUAFSystemFactoryAsset>& InAsset, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl)
{
	using namespace UE::UAF;

	ensure(!System.IsValid()); // Calling this twice indicates that DestroySystem should have been called beforehand
	
	if (System.IsValid())
	{
		return FUAFWeakSystemReference(System);
	}

	if (!InAsset.IsValid() || !InAsset.Get().Validate())
	{
		return FUAFWeakSystemReference();
	}

	if (!InputVariableContext.IsValid())
	{
		InputVariableContext = FUAFInputVariableContext::Create();
	}

	System = FSystemReference(InAsset, InModifier.GetObject(), EAnimNextModuleInitMethod::InitializeAndPauseInEditor, InputVariableContext);
	if (!System.IsValid())
	{
		return FUAFWeakSystemReference();
	}

	System.BindOutputToAdapter(*InMeshImpl);

	// Non-actor anim context: PoseSearch utilities resolve the animating mesh's transform through the modifier
	UObject* ModifierObject = InModifier.GetObject();
	if (UEntitySkeletalAnimationBase* SkeletalAnimationModifier = Cast<UEntitySkeletalAnimationBase>(ModifierObject))
	{
		SkeletalAnimationModifier->SetAnimContextMeshComponent(InMeshImpl->GetMeshComponent());
	}

	// Runs before the first user event, so the reference exists before any module component or rig unit needs it.
	System.QueueTask([WeakMeshComponent = TWeakObjectPtr<verse::mesh_component>(InMeshImpl->GetMeshComponent())](const FModuleTaskContext& InContext)
	{
		InContext.AccessComponent<FUAFEntityMeshReferenceModuleComponent>([&WeakMeshComponent](FUAFEntityMeshReferenceModuleComponent& InComponent)
		{
			InComponent.SetMeshComponent(WeakMeshComponent.Get());
		});
		InContext.AccessComponent<FEntityWorldTransformModuleComponent>([&WeakMeshComponent](FEntityWorldTransformModuleComponent& InComponent)
		{
			InComponent.SetMeshComponent(WeakMeshComponent.Get());
		});
	});

	return FUAFWeakSystemReference(System);
}

void FEntitySkeletonModifierSystemFragment::DestroySystem()
{
	if (StaticPrerequisiteSystem.IsValid())
	{
		RemoveStaticPrePhysicsPrerequisite();
	}

	if (DynamicPrerequisiteSystem.IsValid())
	{
		RemoveDynamicPrePhysicsPrerequisite();
	}

	System.Reset();
}

void FEntitySkeletonModifierSystemFragment::RunInitialTickInEditor()
{
#if WITH_EDITOR
	System.RunInitialTickInEditor();
#endif
}