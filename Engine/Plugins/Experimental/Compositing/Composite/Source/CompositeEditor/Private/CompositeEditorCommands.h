// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"
#include "Styling/AppStyle.h"

/**
 * 
 */
class FCompositeEditorCommands : public TCommands<FCompositeEditorCommands>
{
public:
	FCompositeEditorCommands()
		: TCommands<FCompositeEditorCommands>(
			"CompositeEditor",
			NSLOCTEXT("FCompositeEditorCommands", "CompositeEditor", "Composite Editor"),
			NAME_None, FAppStyle::GetAppStyleSetName()
		)
	{ }

	virtual void RegisterCommands() override;

public:
	TSharedPtr<FUICommandInfo> Enable;
};
