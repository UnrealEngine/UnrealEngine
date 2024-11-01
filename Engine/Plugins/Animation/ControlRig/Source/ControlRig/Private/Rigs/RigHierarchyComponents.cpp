// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rigs/RigHierarchyComponents.h"
#include "Rigs/RigHierarchyElements.h"
#include "ControlRigObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigHierarchyComponents)

////////////////////////////////////////////////////////////////////////////////
// FRigBaseComponent
////////////////////////////////////////////////////////////////////////////////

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
	Ar << Key;
}

void FRigBaseComponent::Load(FArchive& Ar)
{
	Ar << Key;
	CachedNameString.Reset();
}
