// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabViewportLayoutEntity.h"

#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "PrefabEditorViewportCapabilityColumns.h"
#include "PrefabEditorViewportLocalCapabilityColumns.h"

FEntityPrefabViewportLayoutEntity::FEntityPrefabViewportLayoutEntity(TSharedRef<SWidget> InViewportWidget,
	UE::Editor::DataStorage::RowHandle InWidgetRow)
	: ViewportWidget(InViewportWidget)
	, WidgetRow(InWidgetRow)
{
	ViewportWidget->SetTag("EntityPrefabViewport");
}

TSharedRef<SWidget> FEntityPrefabViewportLayoutEntity::AsWidget() const
{
	return ViewportWidget;
}

void FEntityPrefabViewportLayoutEntity::SetKeyboardFocus()
{
	using namespace UE::Editor::DataStorage;

	if (const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		if (const FViewportKeyboardFocusColumn* FocusColumn = Storage->GetColumn<FViewportKeyboardFocusColumn>(WidgetRow))
		{
			if (const TSharedPtr<FSimpleDelegate> OnSetKeyboardFocus = FocusColumn->OnSetKeyboardFocus)
			{
				OnSetKeyboardFocus->ExecuteIfBound();
			}
		}
	}
}

void FEntityPrefabViewportLayoutEntity::OnLayoutDestroyed()
{
	// No cleanup needed:
	// - No PIE session to stop
	// - PreviewScene is owned by the toolkit, not the viewport
	// - ViewportClient cleanup handled by shared pointer ref counting
	// - DropHandler cleaned up by SEntityPrefabViewport's destructor
	// - The TEDS UI widget row is removed by the widget itself, since Editor_WidgetTable rows delete with their widget
}

void FEntityPrefabViewportLayoutEntity::SaveConfig(const FString& ConfigSection)
{
	// Nothing defined to be saved
}

FName FEntityPrefabViewportLayoutEntity::GetType() const
{
	static FName DefaultName("Default");
	return DefaultName;
}

void FEntityPrefabViewportLayoutEntity::TakeHighResScreenShot() const
{
	using namespace UE::Editor::DataStorage;

	// Viewports that cannot do this simply do not have the column, which is the case for the built-in one today.
	if (const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		if (const FViewportScreenshotColumn* ScreenshotColumn = Storage->GetColumn<FViewportScreenshotColumn>(WidgetRow))
		{
			if (const TSharedPtr<FSimpleDelegate> OnTakeHighResScreenshot = ScreenshotColumn->OnTakeHighResScreenshot)
			{
				OnTakeHighResScreenshot->ExecuteIfBound();
			}
		}
	}
}
