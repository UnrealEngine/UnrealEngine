// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsSettingsFactory.h"

#include "TedsSettingsColumns.h"
#include "TedsSettingsWidgets.h"

void UTedsSettingsFactory::RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage, IEditorDataStorageUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FSettingsContainerReferenceWidgetConstructor>(FName(TEXT("General.Cell")), TColumn<FSettingsContainerReferenceColumn>());
	DataStorageUi.RegisterWidgetFactory<FSettingsCategoryReferenceWidgetConstructor>(FName(TEXT("General.Cell")), TColumn<FSettingsCategoryReferenceColumn>());
	DataStorageUi.RegisterWidgetFactory<FSettingsSectionWidgetConstructor>(FName(TEXT("General.Cell")), TColumn<FSettingsSectionTag>());
}
