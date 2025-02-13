// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsComponent.h"
#include "PhysicsControlObjectVersion.h"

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
