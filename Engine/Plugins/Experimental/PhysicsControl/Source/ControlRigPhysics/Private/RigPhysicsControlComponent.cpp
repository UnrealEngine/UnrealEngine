// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsControlComponent.h"

////////////////////////////////////////////////////////////////////////////////
// FRigPhysicsControlComponent
////////////////////////////////////////////////////////////////////////////////

void FRigPhysicsControlComponent::Save(FArchive& Ar)
{
	FRigBaseComponent::Save(Ar);

	Ar << ParentBody;
	Ar << ControlData;
	Ar << ControlTarget;
}

void FRigPhysicsControlComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);

	Ar << ParentBody;
	Ar << ControlData;
	Ar << ControlTarget;
}

