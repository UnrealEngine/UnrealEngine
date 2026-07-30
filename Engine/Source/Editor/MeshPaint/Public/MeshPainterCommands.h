// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"
#include "Styling/AppStyle.h"
#include "Templates/SharedPointer.h"

class FUICommandInfo;

/** Base set of mesh painter commands */
class FMeshPainterCommands : public TCommands<FMeshPainterCommands>
{
public:
	MESHPAINT_API FMeshPainterCommands();

	/**
	* Initialize commands
	*/
	MESHPAINT_API virtual void RegisterCommands() override;

public:
	TSharedPtr<FUICommandInfo> IncreaseBrushRadius;
	TSharedPtr<FUICommandInfo> DecreaseBrushRadius;

	TSharedPtr<FUICommandInfo> IncreaseBrushStrength;
	TSharedPtr<FUICommandInfo> DecreaseBrushStrength;

	TSharedPtr<FUICommandInfo> IncreaseBrushFalloff;
	TSharedPtr<FUICommandInfo> DecreaseBrushFalloff;

	TArray<TSharedPtr<FUICommandInfo>> Commands;
};