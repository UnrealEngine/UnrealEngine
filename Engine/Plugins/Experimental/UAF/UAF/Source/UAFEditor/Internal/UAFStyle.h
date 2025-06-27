// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

class UAFEDITOR_API FUAFStyle final : public FSlateStyleSet
{
public:
	static FUAFStyle& Get();

protected:
	static void Register();
	static void Unregister();

private:
	FUAFStyle();

	// Resolve path relative to plugin's resources directory
	static FString InResources(const FString& RelativePath);

	void SetClassIcons();

	void SetVariablesOutlinerStyles();
	
	void SetTraitStyles();
	
	void SetAssetWizardStyles();
};
