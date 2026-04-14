// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsColliderComponent.h"

#include "RigDynamicsObjectVersion.h"

//======================================================================================================================
void FRigDynamicsColliderComponent::Save(FArchive& Ar)
{
	Ar.UsingCustomVersion(FRigDynamicsObjectVersion::GUID);

	FRigBaseComponent::Save(Ar);
	Ar << Colliders;
}

//======================================================================================================================
void FRigDynamicsColliderComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);

	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::HelperStructs)
	{
		Ar << Colliders;
	}
	else
	{
		Ar << Colliders.Boxes;
		Ar << Colliders.Capsules;
		Ar << Colliders.Planes;
	}
}
