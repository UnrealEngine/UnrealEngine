// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabEditorTedsFactory.h"

#include "Elements/Framework/TypedElementRegistry.h"
#include "PrefabEditorViewportPurpose.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefabEditorTedsFactory)

#define LOCTEXT_NAMESPACE "EntityPrefabEditorTedsFactory"

void UEntityPrefabEditorTedsFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	UE::Editor::DataStorage::IUiProvider::FPurposeID SceneGraphOutlinerCellPurposeID =
		UE::Editor::DataStorage::IUiProvider::FPurposeInfo("SceneGraphOutliner", "Cell", NAME_None).GeneratePurposeID();

	DataStorageUi.RegisterWidgetPurpose(
		UE::Editor::DataStorage::IUiProvider::FPurposeInfo("PrefabEditor", "Outliner", NAME_None,
			UE::Editor::DataStorage::IUiProvider::EPurposeType::UniqueByNameAndColumn,
			LOCTEXT("EntityPrefabOutlinerCellPurpose", "Specific purpose to display widgets in the hierarchy view of the prefab editor."),
			SceneGraphOutlinerCellPurposeID));

	UE::Editor::DataStorage::IUiProvider::FPurposeID SceneGraphOutlinerHeaderPurposeID =
		UE::Editor::DataStorage::IUiProvider::FPurposeInfo("SceneGraphOutliner", "Header", NAME_None).GeneratePurposeID();

	DataStorageUi.RegisterWidgetPurpose(
		UE::Editor::DataStorage::IUiProvider::FPurposeInfo("PrefabEditor", "Header", NAME_None,
			UE::Editor::DataStorage::IUiProvider::EPurposeType::UniqueByNameAndColumn,
			LOCTEXT("EntityPrefabOutlinerHeaderPurpose", "Specific purpose to display header widgets in the prefab editor."),
			SceneGraphOutlinerHeaderPurposeID));

	// The viewport is a whole panel widget rather than a cell, so it is UniqueByName: one factory wins outright and it
	// is registered without column conditions.
	DataStorageUi.RegisterWidgetPurpose(
		UE::Editor::DataStorage::IUiProvider::FPurposeInfo(
			UE::EntityPrefabEditor::ViewportPurposeNamespace, UE::EntityPrefabEditor::ViewportPurposeName, NAME_None,
			UE::Editor::DataStorage::IUiProvider::EPurposeType::UniqueByName,
			LOCTEXT("EntityPrefabViewportPurpose", "Widget that displays the viewport in the Entity Prefab Editor.")));
}

#undef LOCTEXT_NAMESPACE
