// Copyright Epic Games, Inc. All Rights Reserved.
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterface/PropertyInterface.h"

#include "UObject/AssetRegistryTagsContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PropertyInterfaceBlueprint)

void UPropertyInterfaceBlueprint::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);
	if (Cast<UPropertyInterfaceGeneratedClass>(GeneratedClass))
	{
		Context.AddTag(Cast<UPropertyInterfaceGeneratedClass>(GeneratedClass)->GetPropertiesAssetRegistryTag());
	}
}
