// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateStyle.h"

/** A Style set for Footage Retrieval window */
class FCaptureManagerTabStyle : public FSlateStyleSet
{
public:

	virtual const FName& GetStyleSetName() const override;
	static const FCaptureManagerTabStyle& Get();

	static void ReloadTextures();

private:

	FCaptureManagerTabStyle();

	static FName StyleName;
};