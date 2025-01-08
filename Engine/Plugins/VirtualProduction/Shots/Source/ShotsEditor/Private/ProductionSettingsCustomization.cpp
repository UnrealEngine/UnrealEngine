// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProductionSettingsCustomization.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Modules/ModuleManager.h"
#include "ProductionSettings.h"
#include "Widgets/Input/SComboButton.h"

TSharedRef<IDetailCustomization> FProductionSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FProductionSettingsCustomization);
}

void FProductionSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
	DetailBuilder.GetObjectsBeingCustomized(CustomizedObjects);

	PropertyUtilities = DetailBuilder.GetPropertyUtilities();

	// Ensure that we are only customizing one object
	if (CustomizedObjects.Num() != 1)
	{
		return;
	}

	// Ensure that we are only customizing one object
	UProductionSettings* CustomizedProductionSettings = Cast<UProductionSettings>(CustomizedObjects[0]);
	if (CustomizedProductionSettings != GetDefault<UProductionSettings>())
	{
		return;
	}

	// Hide the default active production property, and replace with a combo button listing the available productions in this project
 	TSharedRef<IPropertyHandle> ActiveProductionNameHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UProductionSettings, ActiveProductionName));
 	DetailBuilder.HideProperty(ActiveProductionNameHandle);

 	DetailBuilder.AddCustomRowToCategory(ActiveProductionNameHandle, ActiveProductionNameHandle->GetPropertyDisplayName())
		.NameContent()
		[
			ActiveProductionNameHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			SNew(SComboButton)
				.VAlign(VAlign_Center)
				.OnGetMenuContent(this, &FProductionSettingsCustomization::BuildProductionNameMenu)
				.ButtonContent()
				[
					SNew(STextBlock).Text(this, &FProductionSettingsCustomization::GetActiveProductionName)
						.Font(IDetailLayoutBuilder::GetDetailFont())
				]
		];
}

TSharedRef<SWidget> FProductionSettingsCustomization::BuildProductionNameMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	// Always add a "None" option to set the active production to None
	FName NoActiveProductionName = NAME_None;
	MenuBuilder.AddMenuEntry(
		FText::FromName(NoActiveProductionName),
		FText::FromName(NoActiveProductionName),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateRaw(this, &FProductionSettingsCustomization::SetActiveProduction, NoActiveProductionName)),
		NAME_None,
		EUserInterfaceActionType::None
	);

	const UProductionSettings* const ProductionSettings = GetDefault<UProductionSettings>();

	// Add a menu option with the production name for each production available in this project
	TArray<FName> ProductionNames;
	for (const FCinematicProduction& Production : ProductionSettings->Productions)
	{
		ProductionNames.Add(Production.ProductionName);
	}

	for (FName Name : ProductionNames)
	{
		MenuBuilder.AddMenuEntry(
			FText::FromName(Name),
			FText::FromName(Name),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateRaw(this, &FProductionSettingsCustomization::SetActiveProduction, Name)),
			NAME_None,
			EUserInterfaceActionType::None
		);
	}

	return MenuBuilder.MakeWidget();
}

FText FProductionSettingsCustomization::GetActiveProductionName() const
{
 	const UProductionSettings* const ProductionSettings = GetDefault<UProductionSettings>();
	return FText::FromName(ProductionSettings->ActiveProductionName);
}

void FProductionSettingsCustomization::SetActiveProduction(FName ProductionName)
{
	UProductionSettings* ProductionSettings = GetMutableDefault<UProductionSettings>();
	ProductionSettings->SetActiveProduction(ProductionName);

	// The active production influences whether certain sequencer settings are writable or read-only.
	// This forces the details view of the other sequencer settings categories to refresh immediately to respect the new property flags.
	PropertyUtilities->RequestForceRefresh();
}
