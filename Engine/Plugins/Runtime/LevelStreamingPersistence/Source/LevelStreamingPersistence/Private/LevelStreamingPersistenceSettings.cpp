// Copyright Epic Games, Inc. All Rights Reserved.

#include "LevelStreamingPersistenceSettings.h"
#include "UObject/UnrealType.h"

TArray<FString> ULevelStreamingPersistenceSettings::ListClassProperties()
{
	TSet<FString> Options;
	for (const FLevelStreamingPersistenceClassSettings& EditableProp : PersistenceSettingsPerClass)
	{
		if (UClass* Class = EditableProp.ObjectClass.TryLoadClass<UObject>())
		{
			for (TFieldIterator<FProperty> PropertyIt(Class); PropertyIt; ++PropertyIt)
			{
				// Properties that aren't instance editable aren't supported for persistence.
				// For BP variables, users can just mark them instance editable. For native
				// variables, they should be EditAnywhere, EditInstanceOnly, etc.
				if (!PropertyIt->HasAnyPropertyFlags(CPF_DisableEditOnInstance))
				{
					Options.Add(PropertyIt->GetPathName());
				}
			}
		}
	}

	TArray<FString> OptionsSorted = Options.Array();
	OptionsSorted.Sort();
	return OptionsSorted;
}

TArray<FLevelStreamingPersistentProperty> ULevelStreamingPersistenceSettings::GetPersistedProperties() const
{
	// Convert into TSets to avoid duplicate entries
	TSet<FLevelStreamingPersistentProperty> Result;

	// First, append directly configured property paths. This was the original, INI-only way to configure properties to persist.
	Result.Append(Properties);

	// Then, iterate the project settings exposed class settings and gather properties from there.
	for (const FLevelStreamingPersistenceClassSettings& EditableProp : PersistenceSettingsPerClass)
	{
		for (const FString& PublicProp : EditableProp.PublicPersistedProps)
		{
			FLevelStreamingPersistentProperty RawProp;
			RawProp.Path = PublicProp;
			RawProp.bIsPublic = true;
			Result.Add(RawProp);
		}

		for (const FString& PrivateProp : EditableProp.PrivatePersistedProps)
		{
			FLevelStreamingPersistentProperty RawProp;
			RawProp.Path = PrivateProp;
			RawProp.bIsPublic = false;
			Result.Add(RawProp);
		}

	}

	return Result.Array();
}