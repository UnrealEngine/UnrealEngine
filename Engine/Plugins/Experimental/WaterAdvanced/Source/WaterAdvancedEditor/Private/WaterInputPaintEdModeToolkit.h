// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Toolkits/BaseToolkit.h"

/** Mode panel for the Water Input Paint editor mode. Surfaces the tool palette + active tool properties. */
class FWaterInputPaintEdModeToolkit : public FModeToolkit
{
public:
	FWaterInputPaintEdModeToolkit();

	/** FModeToolkit interface */
	virtual void Init(const TSharedPtr<IToolkitHost>& InitToolkitHost, TWeakObjectPtr<UEdMode> InOwningMode) override;
	virtual void GetToolPaletteNames(TArray<FName>& PaletteNames) const override;

	virtual FName GetToolkitFName() const override;
	virtual FText GetBaseToolkitName() const override;
};
