// Copyright Epic Games, Inc. All Rights Reserved.

#include "ICharacterEditToolsEditorModule.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "UObject/UObjectIterator.h"

#if WITH_EDITOR
namespace UE::CharacterEditTools::Private
{
	ICharacterEditToolsEditorModule* EditorModule = nullptr;
}

ICharacterEditToolsEditorModule* ICharacterEditToolsEditorModule::Get()
{
	return UE::CharacterEditTools::Private::EditorModule;
}

void ICharacterEditToolsEditorModule::SetEditorModule(ICharacterEditToolsEditorModule* Module)
{
	UE::CharacterEditTools::Private::EditorModule = Module;

	if (!Module)
	{
		return;
	}

	// Configs loaded before this module started could not reach the editor initializer.
	for (TObjectIterator<UCharacterMaterialEditConfig> It; It; ++It)
	{
		UCharacterMaterialEditConfig* Config = Cast<UCharacterMaterialEditConfig>(*It);
		if (IsValid(Config) && !Config->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
		{
			Module->InitializeHierarchy(Config);
		}
	}
}
#endif