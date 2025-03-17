// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterPaletteItem.h"

#include "MetaHumanCharacterEditorPipeline.h"

FMetaHumanPaletteItemKey FMetaHumanCharacterPaletteItem::GetItemKey() const
{
	return FMetaHumanPaletteItemKey(PrincipalAsset, Variation);
}

FText FMetaHumanCharacterPaletteItem::GetOrGenerateDisplayName() const
{
#if WITH_EDITORONLY_DATA
	if (!DisplayName.IsEmpty())
	{
		return DisplayName;
	}
#endif // WITH_EDITORONLY_DATA

	// No user-defined display name, so generate one from asset name and variation, if any.

	if (Variation == NAME_None)
	{
		return FText::FromString(PrincipalAsset->GetName());
	}

	FString VariationString;
	if (Variation.GetComparisonIndex() == FName(NAME_None).GetComparisonIndex())
	{
		// The text part of the name is empty but there's a valid number, so just display the
		// number.
		//
		// Otherwise, the string would be "None_3" if the number were 3, for example.
		VariationString = LexToString(Variation.GetNumber());
	}
	else if (Variation.GetNumber() == NAME_NO_NUMBER)
	{
		// There's a valid text part, but no number
		VariationString = Variation.GetPlainNameString();
	}
	else
	{
		// There's a valid text part and a number
		//
		// Concatenate them with a space instead of an underscore, as it looks nicer.
		VariationString = FString::Format(TEXT("{0} {1}"), { Variation.GetPlainNameString(), Variation.GetNumber() });
	}

	return FText::FromString(FString::Format(TEXT("{0} ({1})"), { PrincipalAsset->GetName(), VariationString }));
}
