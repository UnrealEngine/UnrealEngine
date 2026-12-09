// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IEntitySkeletonModifierImplInterface.h"

#include "EntityModifiersUtils.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "Graph/UAFIncomingPoseComponent.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/ModuleTaskContext.h"
#include "Module/UAFWeakSystemReference.h"
#include "UAF/ValueRuntime/ValueBundle.h"

void IEntitySkeletonModifierImplInterface::OnAttachInput(TInterfaceInstance<verse::modifier> InModifier, FUAFWeakSystemReference InPrerequisiteSystem) const
{
	using namespace UE::UAF;
	using namespace verse::Modifiers;
	
	FEntitySkeletonModifierSystemFragment* Fragment = GetMassFragmentFor<FEntitySkeletonModifierSystemFragment>(InModifier);
	if (Fragment == nullptr || !Fragment->IsValid())
	{
		return;
	}

	// Publish the incoming pose (the entry below's output, or the ref pose at the base) to the system's input.
	const FAnimNextVariableReference InputPoseRef = FUAFRunAnimNodeData::GetInputPoseVariableReference();
	FUAFWeakSystemReference(Fragment->System).QueueTask([InputPoseRef, InPrerequisiteSystem](const FModuleTaskContext& InContext)
	{
		FUAFValueBundle InputBundle;
		if (InPrerequisiteSystem.IsValid())
		{
			InputBundle.SetAsSystemOutput(InPrerequisiteSystem);
		}
		else
		{
			InputBundle.SetAsRefPose();
		}

		InContext.AccessVariable<FUAFValueBundle>(InputPoseRef, [&InputBundle](FUAFValueBundle& InVariableBundle)
		{
			InVariableBundle = InputBundle;
		});

		if (FAnimNextModuleInstance* ModuleInstance = InContext.GetModuleInstance())
		{
			ModuleInstance->GetOrAddComponent<FUAFIncomingPoseComponent>().SetIncomingPose(MoveTemp(InputBundle));
		}
	});

	// Tick the entry below first so the pose read above is this frame's, not last frame's. Recorded for OnDetachInput.
	if (InPrerequisiteSystem.IsValid())
	{
		Fragment->AddDynamicPrePhysicsPrerequisite(InPrerequisiteSystem);
	}
}

void IEntitySkeletonModifierImplInterface::OnDetachInput(TInterfaceInstance<verse::modifier> InModifier) const
{
	using namespace UE::UAF;
	using namespace verse::Modifiers;
	
	FEntitySkeletonModifierSystemFragment* Fragment = GetMassFragmentFor<FEntitySkeletonModifierSystemFragment>(InModifier);
	if (Fragment == nullptr || !Fragment->IsValid())
	{
		return;
	}

	// Un-publish the incoming pose for each link we have so we dont reference stale data
	const FAnimNextVariableReference InputPoseRef = FUAFRunAnimNodeData::GetInputPoseVariableReference();
	FUAFWeakSystemReference(Fragment->System).QueueTask([InputPoseRef](const FModuleTaskContext& InContext)
	{
		InContext.AccessVariable<FUAFValueBundle>(InputPoseRef, [](FUAFValueBundle& InVariableBundle)
		{
			InVariableBundle.SetAsRefPose();
		});

		if (FAnimNextModuleInstance* ModuleInstance = InContext.GetModuleInstance())
		{
			ModuleInstance->GetOrAddComponent<FUAFIncomingPoseComponent>().SetIncomingPose(FUAFValueBundle());
		}
	});

	if (Fragment->IsValid())
	{
		Fragment->RemoveDynamicPrePhysicsPrerequisite();
	}
}
