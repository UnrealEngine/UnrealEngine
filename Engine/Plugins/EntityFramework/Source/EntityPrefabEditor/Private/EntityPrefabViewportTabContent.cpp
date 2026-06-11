// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabViewportTabContent.h"

#include "CoreGlobals.h"
#include "EntityPrefabViewportLayout.h"
#include "Framework/Docking/LayoutService.h"
#include "Misc/ConfigCacheIni.h"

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

	return ViewportLayout;
}
