// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsSolverComponent.h"

#include "RigDynamicsSolver.h"
#include "RigDynamicsObjectVersion.h"

//======================================================================================================================
void FRigDynamicsSolverComponent::Serialize(FArchive& Ar)
{
	Ar << Particles;
	Ar << Colliders;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::Constraints)
	{
		Ar << Constraints;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ConeLimits)
	{
		Ar << ConeLimits;
	}
	Ar << Settings;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::SimulationSpace)
	{
		Ar << SimulationSpaceSettings;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::DragSettings)
	{
		Ar << DragSettings;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::Confiners)
	{
		Ar << Confiners;
	}
}

//======================================================================================================================
void FRigDynamicsSolverComponent::Save(FArchive& Ar)
{
	Ar.UsingCustomVersion(FRigDynamicsObjectVersion::GUID);
	FRigBaseComponent::Save(Ar);
	Serialize(Ar);
}

//======================================================================================================================
void FRigDynamicsSolverComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);
	Serialize(Ar);
}

//======================================================================================================================
FRigDynamicsSolver* FRigDynamicsSolverComponent::GetDynamicsSolver() const
{
	if (!DynamicsSolverPtr.IsValid())
	{
		DynamicsSolverPtr = MakeShared<FRigDynamicsSolver>(TEXT("DynamicsSolver"));
	}
	return DynamicsSolverPtr.Get();
}

