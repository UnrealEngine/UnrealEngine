// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabViewportTabContent.h"

#include "CoreGlobals.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityPrefabViewportLayout.h"
#include "EntityPrefabViewportLayoutEntity.h"
#include "Framework/Docking/LayoutService.h"
#include "Misc/ConfigCacheIni.h"
#include "SEditorViewport.h"
#include "PrefabEditorViewportLocalCapabilityColumns.h"
#include "PrefabEditorViewportPurpose.h"

DEFINE_LOG_CATEGORY_STATIC(LogEntityPrefabViewport, Log, All);

void FEntityPrefabViewportTabContent::SetConfigureWidgetRowDelegate(FConfigurePrefabViewportWidgetRow InDelegate)
{
	ConfigureWidgetRowDelegate = MoveTemp(InDelegate);
}

TSharedPtr<SEditorViewport> FEntityPrefabViewportTabContent::GetFirstViewport()
{
	using namespace UE::Editor::DataStorage;

	if (!ActiveViewportLayout.IsValid())
	{
		return nullptr;
	}

	const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!Storage)
	{
		return nullptr;
	}

	const TMap<FName, TSharedPtr<IEditorViewportLayoutEntity>>& EditorViewports = ActiveViewportLayout->GetViewports();
	for (const TPair<FName, TSharedPtr<IEditorViewportLayoutEntity>>& Pair : EditorViewports)
	{
		if (!Pair.Value.IsValid())
		{
			continue;
		}

		// Every entity in a prefab editor layout is created by FEntityPrefabViewportLayout::FactoryViewport, so this
		// cast is on our own type. The widget it holds is the one that cannot be cast blindly.
		TSharedPtr<FEntityPrefabViewportLayoutEntity> LayoutEntity =
			StaticCastSharedPtr<FEntityPrefabViewportLayoutEntity>(Pair.Value);

		const FViewportEditorViewportColumn* EditorViewportColumn =
			Storage->GetColumn<FViewportEditorViewportColumn>(LayoutEntity->GetWidgetRow());
		if (!EditorViewportColumn)
		{
			continue;
		}

		if (TSharedPtr<SEditorViewport> Viewport = EditorViewportColumn->EditorViewport.Pin())
		{
			return Viewport;
		}
	}

	// Not an error: a viewport supplied through the "PrefabEditor.Viewport" purpose is free not to be an SEditorViewport,
	// in which case it advertises what it can do with the columns in PrefabEditorViewportCapabilityColumns.h and callers
	// should go through those instead of asking for a viewport widget.
	UE_LOGF(LogEntityPrefabViewport, Warning,
		"No viewport in the Entity Prefab Editor's active layout is an SEditorViewport. If the '%ls.%ls' purpose was "
		"overridden, use the viewport capability columns rather than GetFirstViewport().",
		*UE::EntityPrefabEditor::ViewportPurposeNamespace.ToString(),
		*UE::EntityPrefabEditor::ViewportPurposeName.ToString());

	return nullptr;
}

FName FEntityPrefabViewportTabContent::GetLayoutTypeNameFromLayoutString() const
{
	const FString& IniSection = FLayoutSaveRestore::GetAdditionalLayoutConfigIni();

	FString LayoutTypeString;
	if (LayoutString.IsEmpty() ||
		!GConfig->GetString(*IniSection, *(LayoutString + TEXT(".LayoutType")), LayoutTypeString, GEditorPerProjectIni))
	{
		return EditorViewportConfigurationNames::OnePane;
	}

	return *LayoutTypeString;
}

TSharedPtr<FEditorViewportLayout> FEntityPrefabViewportTabContent::FactoryViewportLayout(bool bIsSwitchingLayouts)
{
	TSharedPtr<FEntityPrefabViewportLayout> ViewportLayout = MakeShareable(new FEntityPrefabViewportLayout);
	ViewportLayout->SetIsReplacement(bIsSwitchingLayouts);
	ViewportLayout->SetConfigureWidgetRowDelegate(ConfigureWidgetRowDelegate);

	return ViewportLayout;
}
