// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPhysicsControlComponent.h"
#include "PhysicsControlObjectVersion.h"

//======================================================================================================================
void FRigPhysicsControlComponent::Save(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPhysicsControlObjectVersion::GUID);

	FRigBaseComponent::Save(Ar);
	Ar << ParentBodyComponentKey;
	if (Ar.CustomVer(FPhysicsControlObjectVersion::GUID) >=
		FPhysicsControlObjectVersion::ControlRigControlAddChildBodyComponentKey)
	{
		Ar << ChildBodyComponentKey;
	}
	Ar << ControlData;
	Ar << ControlTarget;
	if (Ar.CustomVer(FPhysicsControlObjectVersion::GUID) >=
		FPhysicsControlObjectVersion::ControlRigControlAddChildBodyComponentKey)
	{
		Ar << ControlMultiplier;
	}
}

//======================================================================================================================
void FRigPhysicsControlComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);
	Ar << ParentBodyComponentKey;
	if (Ar.CustomVer(FPhysicsControlObjectVersion::GUID) >=
		FPhysicsControlObjectVersion::ControlRigControlAddChildBodyComponentKey)
	{
		Ar << ChildBodyComponentKey;
	}
	Ar << ControlData;
	Ar << ControlTarget;
	if (Ar.CustomVer(FPhysicsControlObjectVersion::GUID) >=
		FPhysicsControlObjectVersion::ControlRigControlAddChildBodyComponentKey)
	{
		Ar << ControlMultiplier;
	}
}

//======================================================================================================================
bool FRigPhysicsControlComponent::CanBeAddedTo(
	const FRigElementKey& InElementKey, const URigHierarchy* InHierarchy, FString* OutFailureReason) const
{
	return true;
}

//======================================================================================================================
void FRigPhysicsControlComponent::OnRigHierarchyKeyChanged(
	const FRigHierarchyKey& InOldKey, const FRigHierarchyKey& InNewKey)
{
	FRigBaseComponent::OnRigHierarchyKeyChanged(InOldKey, InNewKey);

	if (InOldKey.IsComponent() && InNewKey.IsComponent())
	{
		if (ParentBodyComponentKey == InOldKey.GetComponent())
		{
			ParentBodyComponentKey = InNewKey.GetComponent();
		}
		if (ChildBodyComponentKey == InOldKey.GetComponent())
		{
			ChildBodyComponentKey = InNewKey.GetComponent();
		}
	}
}
