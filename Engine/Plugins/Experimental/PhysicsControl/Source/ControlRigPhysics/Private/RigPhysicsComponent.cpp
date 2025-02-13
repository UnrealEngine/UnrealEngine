// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsComponent.h"
#include "PhysicsControlObjectVersion.h"
#include "RigPhysicsSolverComponent.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "ControlRigPhysicsModule.h"

//======================================================================================================================
void FRigPhysicsComponent::Save(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPhysicsControlObjectVersion::GUID);

	FRigBaseComponent::Save(Ar);
	Ar << BodySolverSettings;
	Ar << Dynamics;
	Ar << Collision;
	Ar << Joint;
	Ar << BodyData;
	Ar << CurrentKinematicTarget;
	Ar << CurrentKinematicTargetSpace;
	Ar << CurrentBodyData;
}

//======================================================================================================================
void FRigPhysicsComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);
	Ar << BodySolverSettings;
	Ar << Dynamics;
	Ar << Collision;
	Ar << Joint;
	Ar << BodyData;
	Ar << CurrentKinematicTarget;
	Ar << CurrentKinematicTargetSpace;
	Ar << CurrentBodyData;
}

//======================================================================================================================
bool FRigPhysicsComponent::CanBeAddedTo(const FRigElementKey& InElementKey, const URigHierarchy* InHierarchy, FString* OutFailureReason) const
{
	if(InElementKey.Type != ERigElementType::Bone)
	{
		if(OutFailureReason)
		{
			*OutFailureReason = TEXT("Physics components can only be added to bones.");
		}
		return false;
	}
	return true;
}

//======================================================================================================================
void FRigPhysicsComponent::OnAddedToHierarchy(URigHierarchy* InHierarchy, URigHierarchyController* InController)
{
	if(!CVarControlRigPhysicsAutomaticallySetSolver.GetValueOnAnyThread())
	{
		return;
	}
	
	// add a solver if there isn't any
	TArray<const FRigPhysicsSolverComponent*> SolverComponents = InHierarchy->GetComponents<FRigPhysicsSolverComponent>();
	if(SolverComponents.IsEmpty())
	{
		BodySolverSettings.PhysicsSolverComponentKey = InController->AddTopLevelComponent(FRigPhysicsSolverComponent::StaticStruct(), NAME_None);
	}
	else
	{
		BodySolverSettings.PhysicsSolverComponentKey = SolverComponents[0]->GetKey();
	}
	// let the system know we changed something
	InHierarchy->Notify(ERigHierarchyNotification::ComponentContentChanged, this);
}
