// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/Commands/UIAction.h"
#include "Misc/NotNull.h"
#include "UObject/NameTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

struct FToolMenuEntry;
struct FToolMenuSection;
class UCharacterEditViewportProfileTool;
class UToolMenu;
class FUICommandList;
class FEditorViewportClient;

/** Viewport menus shared by character editors. */
namespace UE::CharacterEdit::Viewport
{
	/** Add View Modes and visualizations to the host's registered toolbar menu. */
	UE_API void AddViewModesSubmenu(FToolMenuSection& InSection, FName InViewportToolbarMenuName);

	/** Call from the viewport's BindCommands to enable visualization actions. */
	UE_API void BindVisualizationCommands(FUICommandList& InCommandList, const TSharedRef<FEditorViewportClient>& InClient);

	/** Add Show flags. The host supplies the Use Defaults action. */
	UE_API void AddShowFlagsSubmenu(FToolMenuSection& InSection, FUIAction InUseDefaultsAction = FUIAction());

	/** Bind show flags when SEditorViewport does not bind them. */
	UE_API void BindShowFlagCommands(FUICommandList& InCommandList, const TSharedRef<FEditorViewportClient>& InClient);

	/** Build a profile picker. The menu does not own the tool. */
	UE_API FToolMenuEntry CreateViewportProfileSubmenu(TNotNull<UCharacterEditViewportProfileTool*> InTool);

	/** Add configured profiles in picker order. */
	UE_API void PopulateViewportProfileMenu(UToolMenu* InMenu, TNotNull<UCharacterEditViewportProfileTool*> InTool);

	/** Create a generic per-part viewport debug menu. The menu does not own the tool. */
	UE_API FToolMenuEntry CreateViewportDebugSubmenu(TWeakObjectPtr<UCharacterEditViewportProfileTool> InTool);
}

#undef UE_API
