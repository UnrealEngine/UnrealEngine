// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

class ISlateStyle;

class ANIMNEXTEDITOR_API FAnimNextStyle : public FSlateStyleSet
{
public:
	static FAnimNextStyle& Get();

protected:
	static void Register();
	static void Unregister();

private:
	FAnimNextStyle();

	void SetAssetWizardStyles();
};
