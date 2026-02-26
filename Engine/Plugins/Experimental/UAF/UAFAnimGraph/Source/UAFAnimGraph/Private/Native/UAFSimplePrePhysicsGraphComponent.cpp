// Copyright Epic Games, Inc. All Rights Reserved.

#include "Native/UAFSimplePrePhysicsGraphComponent.h"

#include "Components/SkeletalMeshComponent.h"
#include "Graph/RigUnit_AnimNextRunAnimationGraph_v2.h"
#include "Injection/InjectionSiteTrait.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "Script/UAFScriptContextData.h"
#include "Graph/RigUnit_AnimNextWriteSkeletalMeshComponentPose.h"
#include "Module/ModuleTaskContext.h"
#include "Variables/RigUnit_CopyModuleProxyVariables.h"

TConstArrayView<UE::UAF::FScriptEventInfo> FUAFSimplePrePhysicsGraphComponent::GetScriptEvents()
{
	static const UE::UAF::FScriptEventInfo Events[] = 
	{
		{ .Event = UE::UAF::FScriptEvent(&FUAFSimplePrePhysicsGraphComponent::PrePhysics, FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName) }
	};

	return Events;
}

void FUAFSimplePrePhysicsGraphComponent::PrePhysics(TStructView<FUAFScriptComponent> InScriptComponent, TConstStructView<FUAFScriptContextData> InContextData)
{
	using namespace UE::UAF;
	
	FUAFSimplePrePhysicsGraphComponent& This = InScriptComponent.Get<FUAFSimplePrePhysicsGraphComponent>();
	if (USkeletalMeshComponent* Mesh = This.WeakMesh.Get())
	{
		const FAnimNextModuleContextData& ModuleContextData = InContextData.Get<FAnimNextModuleContextData>();
		FAnimNextExecuteContext Context;
		Context.SetDeltaTime(ModuleContextData.GetDeltaTime());
		Context.SetOwningObject(ModuleContextData.GetModuleInstance().GetObject());

		FScopedExecuteContextData ScopedExecuteContextData(Context, InContextData);
		const int32 LOD = -1;

		FRigUnit_CopyModuleProxyVariables::StaticExecute(Context);

		FRigUnit_AnimNextRunAnimationGraph_v2::StaticExecute(
			Context,
			*This.Graph,
			LOD,
			This.RefPose,
			FAnimNextVariableOverridesCollection(),
			NAME_None,
			This.Pose,
			This.WorkData);

		FRigUnit_AnimNextWriteSkeletalMeshComponentPose::StaticExecute(
			Context,
			This.Pose,
			Mesh);
	}
}

void FUAFSimplePrePhysicsGraphComponent::CallEventByName(TConstStructView<FUAFScriptContextData> InContextData)
{
	if (InContextData.Get<FUAFScriptContextData>().GetEventName() == FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName)
	{
		PrePhysics(*this, InContextData);
	}
}

void FUAFSimplePrePhysicsGraphComponent::OnBindToInstance()
{
	using namespace UE::UAF;

	// This interacts with actors/components at present, so needs to be called from the GT
	check(IsInGameThread());

	// TODO: Once we have I/O reworked, we can remove this hack to get the mesh component reference to use
	FAnimNextModuleInstance& SystemInstance = GetAssetInstance().As<FAnimNextModuleInstance>();
	UActorComponent* HostComponent = Cast<UActorComponent>(SystemInstance.GetObject());
	if (!ensure(HostComponent))
	{
		return;
	}

	AActor* Owner = HostComponent->GetOwner();
	if (!ensure(Owner))
	{
		return;
	}

	// Just try to bind to the first mesh component on the actor for this simple case for now
	USkeletalMeshComponent* Mesh = Owner->FindComponentByClass<USkeletalMeshComponent>();
	if (Mesh == nullptr)
	{
		return;
	}

	SystemInstance.QueueTask(
		FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName,
		[WeakSkeletalMesh = TWeakObjectPtr<USkeletalMeshComponent>(Mesh)](const FModuleTaskContext& InContext)
		{
			FUAFSimplePrePhysicsGraphComponent& ThisComponent = InContext.GetModuleInstance()->GetComponent<FUAFSimplePrePhysicsGraphComponent>();
			ThisComponent.WeakMesh = WeakSkeletalMesh;
			ThisComponent.RefPose.ReferencePose = UE::UAF::FDataRegistry::Get()->GetOrGenerateReferencePose(WeakSkeletalMesh.Get());

			InContext.GetModuleInstance()->AccessVariablesStruct<FInjectionSiteTraitData>([&ThisComponent](FInjectionSiteTraitData& InjectionSiteTraitData)
			{
				ThisComponent.Graph = &InjectionSiteTraitData.Graph;
			});

			check(ThisComponent.Graph);
		});
}