// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetEditorViewportLayout.h"
#include "DataStorage/Handles.h"

#include "CoreMinimal.h"

/**
 * A single viewport pane of the Entity Prefab Editor.
 *
 * The widget is held as a plain SWidget: it comes out of the "PrefabEditor.Viewport" widget purpose and may be any
 * widget at all. Everything this entity has to do to it goes through a capability column on WidgetRow, so nothing here
 * assumes the widget is an SEntityPrefabViewport - or even an SEditorViewport.
 */
class FEntityPrefabViewportLayoutEntity : public IEditorViewportLayoutEntity
{
public:
	FEntityPrefabViewportLayoutEntity(TSharedRef<SWidget> InViewportWidget, UE::Editor::DataStorage::RowHandle InWidgetRow);

	/** The TEDS UI widget row of this pane's viewport, or InvalidRowHandle if it was not created through a purpose. */
	UE::Editor::DataStorage::RowHandle GetWidgetRow() const
	{
		return WidgetRow;
	}

	// IEditorViewportLayoutEntity
	virtual TSharedRef<SWidget> AsWidget() const override;
	virtual void SetKeyboardFocus() override;
	virtual void OnLayoutDestroyed() override;
	virtual void SaveConfig(const FString& ConfigSection) override;
	virtual FName GetType() const override;
	virtual void TakeHighResScreenShot() const override;

protected:
	/** This entity's viewport */
	TSharedRef<SWidget> ViewportWidget;

	/** TEDS UI widget row carrying this viewport's context and capability columns. */
	UE::Editor::DataStorage::RowHandle WidgetRow = UE::Editor::DataStorage::InvalidRowHandle;
};
