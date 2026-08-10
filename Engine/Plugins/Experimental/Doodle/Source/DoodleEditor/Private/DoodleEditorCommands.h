// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"

namespace UE::Doodle
{

class FEditorCommands : public TCommands<FEditorCommands>
{
public:
	FEditorCommands();

	//~ Begin TCommands
	virtual void RegisterCommands() override;
	//~ End TCommands

	/** Command to use for opening the doodle canvas in different contexts */
	TSharedPtr<FUICommandInfo> ToggleOpenDoodleCanvas;

	/** Tool Categories */
	TSharedPtr<FUICommandInfo> FreeDrawToolsCategory;
	TSharedPtr<FUICommandInfo> FreeDrawSettingsCategory;
	TSharedPtr<FUICommandInfo> LineDrawToolsCategory;
	TSharedPtr<FUICommandInfo> LineDrawSettingsCategory;
	TSharedPtr<FUICommandInfo> ShapeDrawToolsCategory;
	TSharedPtr<FUICommandInfo> ShapeDrawSettingsCategory;
	TSharedPtr<FUICommandInfo> BrushSizesCategory;

	/** Selection mode */
	TSharedPtr<FUICommandInfo> ToolSelect;

	/** Free Draw Tools */
	TSharedPtr<FUICommandInfo> ToolFreeDraw;
	TSharedPtr<FUICommandInfo> ToolLasso;

	/** Line Tools */
	TSharedPtr<FUICommandInfo> ToolLine;
	TSharedPtr<FUICommandInfo> ToolArrow;
	TSharedPtr<FUICommandInfo> ToolArrowBidirectional;

	/** Shape Tools */
	TSharedPtr<FUICommandInfo> ToolEllipse;
	TSharedPtr<FUICommandInfo> ToolRectangle;
	TSharedPtr<FUICommandInfo> ToolTriangle;

	/** Brush Sizes */
	TSharedPtr<FUICommandInfo> BrushSmall;
	TSharedPtr<FUICommandInfo> BrushMedium;
	TSharedPtr<FUICommandInfo> BrushLarge;

	/** Misc settings */
	TSharedPtr<FUICommandInfo> ToolStrokeOpacity;
	TSharedPtr<FUICommandInfo> ToolFillOpacity;

	/** Misc Canvas Editor commands */
	TSharedPtr<FUICommandInfo> Reset;
	TSharedPtr<FUICommandInfo> Exit;

	/** Context-specific commands */
	TSharedPtr<FUICommandInfo> CaptureScene;
};

} // UE::Doodle
