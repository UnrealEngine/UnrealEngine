// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rigs/RigHierarchyComponents.h"
#include "Rigs/RigHierarchyElements.h"
#include "ControlRigObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigHierarchyComponents)

////////////////////////////////////////////////////////////////////////////////
// FRigBaseComponent
////////////////////////////////////////////////////////////////////////////////

FRigBaseComponent::FRigBaseComponent(FRigBaseElement* InElement)
	: Element(InElement)
	, ElementKey(InElement->GetKey())
{
}

FRigBaseComponent::~FRigBaseComponent()
{
}

bool FRigBaseComponent::Serialize(FArchive& Ar)
{
	if(Ar.IsLoading())
	{
		Load(Ar);
	}
	else if(Ar.IsSaving())
	{
		Save(Ar);
	}
	return true;
}

void FRigBaseComponent::Save(FArchive& Ar)
{
	Ar << Name;
	Ar << ElementKey;
}

void FRigBaseComponent::Load(FArchive& Ar)
{
	Ar << Name;
	CachedNameString.Reset();
	Ar << ElementKey;
}
