// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"

/** Tool commands for the Water Input Paint editor mode (drives the mode's tool palette). */
class FWaterInputPaintCommands : public TCommands<FWaterInputPaintCommands>
{
public:
	FWaterInputPaintCommands();

	virtual void RegisterCommands() override;
	static TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> GetCommands();

	TSharedPtr<FUICommandInfo> PaintTool;

protected:
	TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> Commands;
};
