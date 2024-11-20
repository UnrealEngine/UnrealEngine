// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsComponents.h"

////////////////////////////////////////////////////////////////////////////////
// FRigPhysicsComponent
////////////////////////////////////////////////////////////////////////////////

void FRigPhysicsComponent::Save(FArchive& Ar)
{
	FRigBaseComponent::Save(Ar);

	Ar << BodySolverSettings;
	Ar << Dynamics;
	Ar << Collision;
	Ar << Articulation;
}

void FRigPhysicsComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);
	Ar << BodySolverSettings;
	Ar << Dynamics;
	Ar << Collision;
	Ar << Articulation;
}

