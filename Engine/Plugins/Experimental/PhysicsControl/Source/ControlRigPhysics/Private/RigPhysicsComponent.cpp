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

