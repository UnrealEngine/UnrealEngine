// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsControlComponent.h"

//======================================================================================================================
void FRigPhysicsControlComponent::Save(FArchive& Ar)
{
	FRigBaseComponent::Save(Ar);
	Ar << ParentBodyComponentKey;
	Ar << ControlData;
	Ar << ControlTarget;
}

//======================================================================================================================
void FRigPhysicsControlComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);
	Ar << ParentBodyComponentKey;
	Ar << ControlData;
	Ar << ControlTarget;
}

//======================================================================================================================
bool FRigPhysicsControlComponent::CanBeAddedTo(
	const FRigElementKey& InElementKey, const URigHierarchy* InHierarchy, FString* OutFailureReason) const
{
	if(OutFailureReason)
	{
		*OutFailureReason = TEXT("Physics control component is currently not supported.");
	}
	return false;
}
