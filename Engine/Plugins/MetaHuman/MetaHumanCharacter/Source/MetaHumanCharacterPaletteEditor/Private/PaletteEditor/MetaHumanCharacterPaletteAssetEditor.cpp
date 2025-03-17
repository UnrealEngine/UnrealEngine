// Copyright Epic Games, Inc. All Rights Reserved.

#include "PaletteEditor/MetaHumanCharacterPaletteAssetEditor.h"
#include "PaletteEditor/MetaHumanCharacterPaletteEditorToolkit.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPalette.h"

void UMetaHumanCharacterPaletteAssetEditor::GetObjectsToEdit(TArray<UObject*>& OutObjectsToEdit)
{
	if (bIsPaletteEditable)
	{
		OutObjectsToEdit.Add(CharacterPalette);
	}
	else
	{
		OutObjectsToEdit.Add(CharacterInstance);
	}
}

TSharedPtr<FBaseAssetToolkit> UMetaHumanCharacterPaletteAssetEditor::CreateToolkit()
{
	return MakeShared<FMetaHumanCharacterPaletteEditorToolkit>(this);
}

void UMetaHumanCharacterPaletteAssetEditor::SetObjectToEdit(UMetaHumanCharacterPalette* InObject)
{
	check(InObject);

	CharacterPalette = InObject;
	CharacterInstance = CharacterPalette->GetDefaultInstance();

	bIsPaletteEditable = true;
}

void UMetaHumanCharacterPaletteAssetEditor::SetObjectToEdit(UMetaHumanCharacterInstance* InObject)
{
	check(InObject);

	CharacterInstance = InObject;
	CharacterPalette = CharacterInstance->GetCharacterPalette();
	// It's possible for an Instance to be created with a null Palette, but callers should not
	// try to open this asset editor on an Instance that's in that state.
	check(CharacterPalette);

	bIsPaletteEditable = false;
}
