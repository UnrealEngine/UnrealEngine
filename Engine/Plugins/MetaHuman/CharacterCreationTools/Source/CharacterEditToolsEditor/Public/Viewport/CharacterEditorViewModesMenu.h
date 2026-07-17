// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"
#include "Templates/SharedPointer.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

struct FToolMenuSection;
class FUICommandList;
class FEditorViewportClient;

/**
 * Builds a character editor's viewport "View Modes" submenu: the engine base modes plus the extra GPU
 * visualization modes (Buffer / Nanite / Lumen / Substrate / Groom / Virtual Shadow Map), added by extending
 * the engine submenu rather than forking it.
 */
struct FCharacterEditorViewModesMenu
{
	/** Adds the engine View Modes submenu to InSection and extends it with the visualization modes.
	 *  InViewportToolbarMenuName is the name the host registered its viewport toolbar menu under. */
	static UE_API void AddViewModesSubmenu(FToolMenuSection& InSection, FName InViewportToolbarMenuName);

	/** Binds the visualization command sets onto the viewport's command list. Call from the host viewport's
	 *  BindCommands, else the visualization entries render but do nothing. */
	static UE_API void BindVisualizationCommands(FUICommandList& InCommandList, const TSharedRef<FEditorViewportClient>& InClient);
};

#undef UE_API
