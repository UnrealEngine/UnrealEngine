// Copyright Epic Games, Inc. All Rights Reserved.

#include "Styling/SlateColor.h"
#include "UObject/PropertyTag.h"
#include "Styling/StyleColors.h"
#include "SlateGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SlateColor)

bool FSlateColor::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	if (Tag.GetType().IsStruct(NAME_Color))
	{
		FColor OldColor;
		Slot << OldColor;
		*this = FSlateColor(FLinearColor(OldColor));

		return true;
	}
	else if (Tag.GetType().IsStruct(NAME_LinearColor))
	{
		FLinearColor OldColor;
		Slot << OldColor;
		*this = FSlateColor(OldColor);

		return true;
	}

	return false;
}

const FLinearColor& FSlateColor::GetColorFromTable() const
{
	return USlateThemeManager::Get().GetColor(ColorTableId);
}

const FLinearColor& FSlateColor::GetColor( const FWidgetStyle& InWidgetStyle ) const
{
	switch(ColorUseRule)
	{
	default:
	case ESlateColorStylingMode::UseColor_Foreground:
	case ESlateColorStylingMode::UseColor_UseStyle:
		return InWidgetStyle.GetForegroundColor();

	case ESlateColorStylingMode::UseColor_Specified:
		return SpecifiedColor;

	case ESlateColorStylingMode::UseColor_ColorTable:
		return GetColorFromTable();

	case ESlateColorStylingMode::UseColor_Foreground_Subdued:
		return InWidgetStyle.GetSubduedForegroundColor();
	};
}
