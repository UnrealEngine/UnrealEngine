// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/GeneralWidgetRegistrationFactory.h"

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#define LOCTEXT_NAMESPACE "TypedElementsUI_GeneralRegistration"

const FName UGeneralWidgetRegistrationFactory::CellPurpose(TEXT("General.Cell"));
const FName UGeneralWidgetRegistrationFactory::LargeCellPurpose(TEXT("General.Cell.Large"));
const FName UGeneralWidgetRegistrationFactory::HeaderPurpose(TEXT("General.Header"));
const FName UGeneralWidgetRegistrationFactory::CellDefaultPurpose(TEXT("General.Cell.Default"));
const FName UGeneralWidgetRegistrationFactory::HeaderDefaultPurpose(TEXT("General.Header.Default"));

void UGeneralWidgetRegistrationFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	DataStorageUi.RegisterWidgetPurpose(CellPurpose, IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("GeneralCellPurpose", "General purpose widgets that can be used as cells for specific columns or column combinations."));

	DataStorageUi.RegisterWidgetPurpose(LargeCellPurpose, IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("GeneralLargeCellPurpose", "General purpose widgets that are specifically designed to be embedded in a space larger than a single cell."));

	DataStorageUi.RegisterWidgetPurpose(HeaderPurpose, IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("GeneralHeaderPurpose", "General purpose widget that can be used as a header."));

	DataStorageUi.RegisterWidgetPurpose(HeaderDefaultPurpose, IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("GeneralHeaderDefaultPurpose", "The default widget to use in headers if no other specialization is provided."));
	
	DataStorageUi.RegisterWidgetPurpose(CellDefaultPurpose, IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("GeneralCellDefaultPurpose", "The default widget to use in cells if no other specialization is provided."));
}

#undef LOCTEXT_NAMESPACE
