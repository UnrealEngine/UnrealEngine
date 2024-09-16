// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigMapperLinkedDefinitionsAssetTypeActions.h"

#include "RigMapperDefinition.h"

UClass* FRigMapperLinkedDefinitionsAssetTypeActions::GetSupportedClass() const
{
	return URigMapperLinkedDefinitions::StaticClass();
}

FText FRigMapperLinkedDefinitionsAssetTypeActions::GetName() const
{
	return INVTEXT("Rig Mapper Linked Definitions");
}

FColor FRigMapperLinkedDefinitionsAssetTypeActions::GetTypeColor() const
{
	return FColor::Yellow;
}

uint32 FRigMapperLinkedDefinitionsAssetTypeActions::GetCategories()
{
	return EAssetTypeCategories::Animation;
}
