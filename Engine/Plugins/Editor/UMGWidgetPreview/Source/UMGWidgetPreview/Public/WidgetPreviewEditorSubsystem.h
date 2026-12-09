// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorSubsystem.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "WidgetPreviewEditorSubsystem.generated.h"

#define UE_API UMGWIDGETPREVIEW_API

class UObject;
class UUserWidget;
class UWidgetBlueprint;
class UWidgetPreview;

/**
 * Creates Widget Previews, which run a Widget Blueprint in the Widget Preview editor without PIE, and resets that editor.
 * A preview is a WidgetPreview object; its widget_type and slot_widget_types properties choose what it shows.
 * Close a preview's editor with AssetEditorSubsystem.close_all_editors_for_asset.
 */
UCLASS(MinimalAPI)
class UWidgetPreviewEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	/**
	 * Creates an unsaved Widget Preview of a widget blueprint, as the Content Browser's Preview entry does. The preview is named
	 * <Blueprint>_Preview in the transient package; a later call for a blueprint of the same name, in any folder, reuses and
	 * resets that object.
	 * Opens no editor; the Preview entry opens the preview afterwards, and a script opens it with
	 * AssetEditorSubsystem.open_editor_for_assets, which needs the editor UI. Save As in its editor makes it an asset. Not undoable.
	 * @param WidgetBlueprint The compiled, writable widget blueprint, e.g. "/Game/UI/WBP_Menu.WBP_Menu". The editor builds the
	 *                        widget only if its class settings allow "Can Call Initialized Without Player Context".
	 * @return The preview.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Widget Preview")
	UE_API UWidgetPreview* CreateWidgetPreview(UWidgetBlueprint* WidgetBlueprint);

	/**
	 * Rebuilds the previewed widget in the open Widget Preview editor, as its Reset button does, which runs the widget's
	 * construction code again. Not undoable; does not mark the preview modified.
	 * @param WidgetPreview The preview to reset, open in the Widget Preview editor.
	 * @return The new widget instance, in the editor's preview world.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "UMG|Widget Preview")
	UE_API UUserWidget* ResetWidgetPreview(UWidgetPreview* WidgetPreview);

	//~ Begin IToolsetProvider
	virtual bool UsesInstanceDispatch() const override { return true; }
	UE_API virtual UObject* ResolveToolDispatchTarget() const override;
	//~ End IToolsetProvider
};

#undef UE_API
