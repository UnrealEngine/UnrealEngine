// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsConstraintComponent.h"

#include "RigDynamicsObjectVersion.h"

//======================================================================================================================
void FRigDynamicsConstraintComponent::Serialize(FArchive& Ar)
{
	Ar << ParentComponentKey;
	Ar << ChildComponentKey;
	Ar << ConstraintType;
	Ar << Strength;
	Ar << DampingRatio;
	Ar << ExtraDamping;
	Ar << LengthMultiplier;
	Ar << ExtraLength;
}

//======================================================================================================================
void FRigDynamicsConstraintComponent::Save(FArchive& Ar)
{
	Ar.UsingCustomVersion(FRigDynamicsObjectVersion::GUID);
	FRigBaseComponent::Save(Ar);
	Serialize(Ar);
}

//======================================================================================================================
void FRigDynamicsConstraintComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);
	Serialize(Ar);
}
