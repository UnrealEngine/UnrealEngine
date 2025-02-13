// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsComponent.h"

//======================================================================================================================
void FRigPhysicsComponent::Save(FArchive& Ar)
{
	FRigBaseComponent::Save(Ar);
	Ar << BodySolverSettings;
	Ar << Dynamics;
	Ar << Collision;
	Ar << Joint;
}

//======================================================================================================================
void FRigPhysicsComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);
	Ar << BodySolverSettings;
	Ar << Dynamics;
	Ar << Collision;
	Ar << Joint;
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
