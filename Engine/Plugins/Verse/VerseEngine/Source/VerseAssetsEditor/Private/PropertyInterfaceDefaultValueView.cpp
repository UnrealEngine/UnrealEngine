// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceDefaultValueView.h"
#include "Customizations/MathStructCustomizations.h"
#include "Modules/ModuleManager.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceDefaultValueDetails.h"
#include "PropertyEditorModule.h"

#define LOCTEXT_NAMESPACE "PropertyInterfaceDefaultValueView"

FPropertyInterfaceDefaultValueView::FPropertyInterfaceDefaultValueView(UPropertyInterfaceBlueprint* EditedBlueprint)
	: PropertyInterfaceBlueprint(EditedBlueprint)
{
}

void FPropertyInterfaceDefaultValueView::Initialize()
{
	FDetailsViewArgs ViewArgs;
	ViewArgs.bAllowSearch = false;
	ViewArgs.bHideSelectionTip = false;
	ViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomPropertyTypeLayout(FName("vector2"), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FMathStructCustomization::MakeInstance));
	PropertyModule.RegisterCustomPropertyTypeLayout(FName("vector3"), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FMathStructCustomization::MakeInstance));
	PropertyModule.RegisterCustomPropertyTypeLayout(FName("rotation"), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FMathStructCustomization::MakeInstance));

	DetailsView = PropertyModule.CreateDetailView(ViewArgs);
	TWeakPtr< FPropertyInterfaceDefaultValueView > LocalWeakThis = SharedThis(this);
	FOnGetDetailCustomizationInstance LayoutDetails = FOnGetDetailCustomizationInstance::CreateStatic(&FPropertyInterfaceDefaultValueDetails::MakeInstance, LocalWeakThis);
	DetailsView->RegisterInstancedCustomPropertyLayout(UPropertyInterfaceBlueprint::StaticClass(), LayoutDetails);
	DetailsView->SetObject(GetPropertyInterfaceBlueprint());
}

UPropertyInterfaceBlueprint* FPropertyInterfaceDefaultValueView::GetPropertyInterfaceBlueprint() const
{
	return PropertyInterfaceBlueprint.Get();
}

TSharedPtr<SWidget> FPropertyInterfaceDefaultValueView::GetWidget() const
{
	return DetailsView;
}

FPropertyInterfaceDefaultValueView::~FPropertyInterfaceDefaultValueView()
{
}
#undef LOCTEXT_NAMESPACE