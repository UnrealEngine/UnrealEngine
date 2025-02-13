// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsSolverComponent.h"

#include "Rigs/RigHierarchy.h"

//======================================================================================================================
void FRigPhysicsSolverComponent::Save(FArchive& Ar)
{
	FRigBaseComponent::Save(Ar);
	Ar << SolverSettings;
	Ar << SimulationSpaceSettings;
}

//======================================================================================================================
void FRigPhysicsSolverComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);
	Ar << SolverSettings;
	Ar << SimulationSpaceSettings;
}
