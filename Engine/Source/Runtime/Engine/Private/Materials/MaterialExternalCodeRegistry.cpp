// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialExternalCodeRegistry.h"
#include "Misc/Parse.h"

MaterialExternalCodeRegistry& MaterialExternalCodeRegistry::Get()
{
	static MaterialExternalCodeRegistry Instance;
	return Instance;
}

MaterialExternalCodeRegistry::MaterialExternalCodeRegistry()
{
	BuildMapToExternalDeclarations();
}

void MaterialExternalCodeRegistry::BuildMapToExternalDeclarations()
{
	if (const UMaterialExternalCodeCollection* ExternalCodeCollection = GetDefault<UMaterialExternalCodeCollection>())
	{
		ExternalCodeDeclarationMap.Reserve(ExternalCodeCollection->ExternalCodeDeclarations.Num());

		for (const FMaterialExternalCodeDeclaration& InExternalCode : ExternalCodeCollection->ExternalCodeDeclarations)
		{
			if (ExternalCodeDeclarationMap.Contains(InExternalCode.Name))
			{
				UE_LOG(LogMaterial, Error, TEXT("External HLSL code declaration in material IR must not be overloaded, but '%s' is defined more than once"), *InExternalCode.Name.ToString());
				continue;
			}
			ExternalCodeDeclarationMap.Add(InExternalCode.Name) = &InExternalCode;
		}
	}
}

const FMaterialExternalCodeDeclaration* MaterialExternalCodeRegistry::FindExternalCode(const FName& InExternalCodeIdentifier) const
{
	if (const FMaterialExternalCodeDeclaration* const* Entry = ExternalCodeDeclarationMap.Find(InExternalCodeIdentifier))
	{
		return *Entry;
	}
	return nullptr;
}
