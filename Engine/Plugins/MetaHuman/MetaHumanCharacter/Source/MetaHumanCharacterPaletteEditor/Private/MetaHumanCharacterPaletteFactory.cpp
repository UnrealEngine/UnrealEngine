// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterPaletteFactory.h"
#include "MetaHumanCharacterPalette.h"
#include "Editor/EditorEngine.h"

extern UNREALED_API UEditorEngine* GEditor;

UMetaHumanCharacterPaletteFactory::UMetaHumanCharacterPaletteFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = UMetaHumanCharacterPalette::StaticClass();
}

UObject* UMetaHumanCharacterPaletteFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* Context, FFeedbackContext* Warn)
{
	UMetaHumanCharacterPalette* NewPalette = NewObject<UMetaHumanCharacterPalette>(InParent, InClass, InName, InFlags | RF_Transactional);
	NewPalette->SetDefaultPipeline();
	return NewPalette;
}
