// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

/** The Slate style set of the Verse content browser */
class FVerseContentBrowserStyle final : public FSlateStyleSet
{
public:
	/** The Verse mark, sized and tinted for a Content Browser tile */
	static const FName VerseClassThumbnail;

	/** The Verse mark, sized for an icon in a line of text */
	static const FName VerseIcon;

	static FName GetVerseContentBrowserStyleSetName();

	static void Register();

	static void Unregister();

private:
	FVerseContentBrowserStyle();

	static TUniquePtr<FVerseContentBrowserStyle> Instance;
};
