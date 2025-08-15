// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Text3DExtensionBase.h"
#include "Text3DTypes.h"
#include "Templates/SharedPointer.h"
#include "Text3DFormatStyleExtensionBase.generated.h"

class FSlateStyleSet;
struct FText3DShapedGlyphText;
struct FTextBlockStyle;

/** Extension that handles formatting styles for Text3D */
UCLASS(MinimalAPI, Abstract)
class UText3DFormatStyleExtensionBase : public UText3DExtensionBase
{
	GENERATED_BODY()

public:
	UText3DFormatStyleExtensionBase()
		: UText3DExtensionBase(UE::Text3D::Priority::Style)
	{}

	/** Default style used by text when no other style is applied */
	virtual TSharedPtr<FTextBlockStyle> GetDefaultStyle() const
	{
		return nullptr;
	}

	/** Custom defined styles to apply on text */
	virtual TSharedPtr<FSlateStyleSet> GetCustomStyles() const
	{
		return nullptr;
	}
};
