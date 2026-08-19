// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySkeletonModifierSystemFragment.h"

#include "MeshEntityComponentImpl_Skinned.h"
#include "Graph/UAFIncomingPoseComponent.h"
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