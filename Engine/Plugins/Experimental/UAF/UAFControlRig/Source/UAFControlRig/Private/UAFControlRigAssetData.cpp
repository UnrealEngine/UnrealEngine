// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFControlRigAssetData.h"

#include "ControlRig.h"

bool FUAFGraphFactoryAsset_ControlRig::Validate() const
{
	return ControlRigClass != nullptr;
}

void FUAFGraphFactoryAsset_ControlRig::GetObjectReferences(TArray<const UObject*>& OutReferencedObjects) const
{
	OutReferencedObjects.Add(ControlRigClass);
}
