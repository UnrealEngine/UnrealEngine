// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsPropertyNodeFactory.h"

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#define LOCTEXT_NAMESPACE "PropertyEditorFactory"

void UTedsPropertyEditorFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	
	// Register a base table for all property node rows
	TableHandle BasePropertyTable = DataStorage.RegisterTable<FPropertyNameColumn>(FName("BasePropertyTable"));
	
	// Register individual tables for supported each property type
	{
		DataStorage.RegisterTable(TEXT("BoolPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("NumericPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("EnumPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("ObjectPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("StructPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("ArrayPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("TextPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
		DataStorage.RegisterTable(TEXT("OptionalPropertyTable"), FTableRegistrationOptions{.SourceTable = BasePropertyTable});
	}
}

void UTedsPropertyEditorFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	Super::RegisterQueries(DataStorage);
}

void UTedsPropertyEditorFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	
	const IUiProvider::FPurposeInfo PropertyEditorPurpose = IUiProvider::FPurposeInfo(
		"PropertyEditor", "Cell", NAME_None,
		IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("PropertyEditorPurpose", "Widgets that are meant to be displayed in the property editor/details panel."));

	DataStorageUi.RegisterWidgetPurpose(PropertyEditorPurpose);
}
#undef LOCTEXT_NAMESPACE