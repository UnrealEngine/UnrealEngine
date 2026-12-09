// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetEditorViewportLayout.h"
#include "DataStorage/Handles.h"
#include "Delegates/Delegate.h"

#include "CoreMinimal.h"

/**
 * Lets the prefab editor put its context columns on a viewport's TEDS UI widget row before the widget is constructed.
 *
 * The layout owns the moment a pane is created but knows nothing about the editor's state, and the toolkit is the other
 * way around, so the toolkit hands this down through FEntityPrefabViewportTabContent.
 */
DECLARE_DELEGATE_OneParam(FConfigurePrefabViewportWidgetRow, UE::Editor::DataStorage::RowHandle /*WidgetRow*/);

class FEntityPrefabViewportLayout : public FAssetEditorViewportLayout
{
public:
	FEntityPrefabViewportLayout();
	virtual ~FEntityPrefabViewportLayout() = default;

	TSharedRef<SWidget> FactoryViewport(FName InTypeName, const FAssetEditorViewportConstructionArgs& ConstructionArgs) override;

	void LoadConfig(const FString& LayoutString) override;
	void SaveConfig(const FString& LayoutString) const override;

	virtual void InvalidateViewports() override;

	/** @see FConfigurePrefabViewportWidgetRow */
	void SetConfigureWidgetRowDelegate(FConfigurePrefabViewportWidgetRow InDelegate)
	{
		ConfigureWidgetRowDelegate = MoveTemp(InDelegate);
	}

private:
	FConfigurePrefabViewportWidgetRow ConfigureWidgetRowDelegate;
};
