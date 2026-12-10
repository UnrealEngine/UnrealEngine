// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceDefaultValueDetails.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "PropertyInterface/PropertyInterface.h"
#include "PropertyInterfaceBlueprint.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "PropertyInterfaceDefaultValueDetails"

FPropertyInterfaceDefaultValueDetails::FPropertyInterfaceDefaultValueDetails(TWeakPtr<FPropertyInterfaceDefaultValueView> InDefaultValueView)
	: DefaultValueView(InDefaultValueView)
{
}

FPropertyInterfaceDefaultValueDetails::~FPropertyInterfaceDefaultValueDetails()
{
}

void FPropertyInterfaceDefaultValueDetails::CustomizeDetails(class IDetailLayoutBuilder& DetailLayout)
{
	DetailLayoutPtr = &DetailLayout;
	const TArray<TWeakObjectPtr<UObject>>& Objects = DetailLayout.GetSelectedObjects();
	check(Objects.Num() > 0);

	if (Objects.Num() == 1)
	{
		PropertyInterfaceBlueprint = CastChecked<UPropertyInterfaceBlueprint>(Objects[0].Get());

		TSharedPtr<const IDetailsView> DetailsView = DetailLayout.GetDetailsViewSharedPtr();

		//Hide all categories
		TArray<FName> CategoryNames;
		DetailLayout.GetCategoryNames(CategoryNames);
		for (FName CategoryName : CategoryNames)
		{
			DetailLayout.HideCategory(CategoryName);
		}

		IDetailCategoryBuilder& DefaultCategory = DetailLayout.EditCategory("DefaultValues", LOCTEXT("DefaultValues", "Default Values"));

		TArray<UObject*> ObjectsToModify;
		UPropertyInterfaceGeneratedClass* GeneratedClass = CastChecked<UPropertyInterfaceGeneratedClass>(PropertyInterfaceBlueprint.Get()->GeneratedClass);
		ObjectsToModify.Add(GeneratedClass->GetDefaultObject());	// Use CDO as the object that owns the properties and the customizer will use it to update default values.

		// Go through properties of the generated class and add them to the default value tab.
		for (FProperty* Property : TFieldRange<FProperty>(GeneratedClass))
		{
			if (Property->HasAnyPropertyFlags(CPF_Edit))
			{
				IDetailPropertyRow* ExternalRow = DefaultCategory.AddExternalObjectProperty(ObjectsToModify, Property->GetFName());
				if (ExternalRow)
				{
					TSharedPtr<IPropertyHandle> PropertyHandle = ExternalRow->GetPropertyHandle();

					ExternalRow->EditCondition(TAttribute<bool>::CreateSP(this, &FPropertyInterfaceDefaultValueDetails::IsDefaultValueEditingEnabled, PropertyHandle), FOnBooleanValueChanged::CreateSP(this, &FPropertyInterfaceDefaultValueDetails::OnDefaultValueEditingChanged, PropertyHandle));
				}
			}
		}
	}
}

bool FPropertyInterfaceDefaultValueDetails::IsDefaultValueEditingEnabled(TSharedPtr<IPropertyHandle> Handle) const
{
	FProperty* DefaultValueProperty = Handle->GetProperty();
	FString OutData;

	return FBlueprintEditorUtils::GetBlueprintVariableMetaData(PropertyInterfaceBlueprint.Get(), DefaultValueProperty->GetFName(), NULL, UPropertyInterfaceGeneratedClass::MD_HasDefaultValue, OutData);
}

void FPropertyInterfaceDefaultValueDetails::OnDefaultValueEditingChanged(bool bCanEdit, TSharedPtr<IPropertyHandle> Handle)
{
	if (FProperty* DefaultValueProperty = Handle->GetProperty())
	{
		if (bCanEdit)
		{
			FBlueprintEditorUtils::SetBlueprintVariableMetaData(PropertyInterfaceBlueprint.Get(), DefaultValueProperty->GetFName(), NULL, UPropertyInterfaceGeneratedClass::MD_HasDefaultValue, TEXT("true"));
		}
		else
		{
			FBlueprintEditorUtils::RemoveBlueprintVariableMetaData(PropertyInterfaceBlueprint.Get(), DefaultValueProperty->GetFName(), NULL, UPropertyInterfaceGeneratedClass::MD_HasDefaultValue);
		}
	}
}
#undef LOCTEXT_NAMESPACE