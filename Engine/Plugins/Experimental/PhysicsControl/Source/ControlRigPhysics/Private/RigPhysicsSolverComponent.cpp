// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsSolverComponent.h"
#include "PhysicsControlObjectVersion.h"
#include "Rigs/RigHierarchy.h"
#if WITH_EDITOR
#include "ControlRigPhysicsEditorStyle.h"
#endif

//======================================================================================================================
void FRigPhysicsSolverComponent::Save(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPhysicsControlObjectVersion::GUID);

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

//======================================================================================================================
#if WITH_EDITOR
const FSlateIcon& FRigPhysicsSolverComponent::GetIconForUI() const
{
	static const FSlateIcon SolverIcon = FSlateIcon(
		FControlRigPhysicsEditorStyle::Get().GetStyleSetName(), "ControlRigPhysics.Component.Solver");
	return SolverIcon;
}
#endif