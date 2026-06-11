// Copyright Epic Games, Inc. All Rights Reserved.

#include "PropertyInterfaceDetails.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceEditor.h"
#include "PropertyInterfaceLayout.h"

#define LOCTEXT_NAMESPACE "PropertyInterfaceDetails"

namespace UE::PropertyInterface::Private
{

TSharedRef<IDetailCustomization> FPropertyInterfaceDetails::MakeInstance(TWeakPtr<FPropertyInterfaceEditor> InPropertyInterfaceEditor)
{
	return MakeShareable(new FPropertyInterfaceDetails(InPropertyInterfaceEditor));
}

FPropertyInterfaceDetails::FPropertyInterfaceDetails(TWeakPtr<FPropertyInterfaceEditor> InPropertyInterfaceEditor)
	: Editor(InPropertyInterfaceEditor)
{
}

FPropertyInterfaceDetails::~FPropertyInterfaceDetails()
{
}


FStructVariableDescription* FPropertyInterfaceDetails::FindStructureFieldByGuid(FGuid Guid)
{
	if (auto Struct = GetPropertyInterface())
	{
		//TODOYO			return FStructureEditorUtils::GetVarDesc(Struct).FindByPredicate(FStructureEditorUtils::FFindByGuidHelper<FStructVariableDescription>(Guid));
	}
	return NULL;
}

void FPropertyInterfaceDetails::CustomizeDetails(class IDetailLayoutBuilder& DetailLayout)
{
	const TArray<TWeakObjectPtr<UObject>>& Objects = DetailLayout.GetSelectedObjects();
	check(Objects.Num() > 0);

	if (Objects.Num() == 1)
	{
		PropertyInterface = CastChecked<UPropertyInterfaceBlueprint>(Objects[0].Get());

		//Hide all categories, but the one we want.
		TArray<FName> CategoryNames;
		DetailLayout.GetCategoryNames(CategoryNames);
		for (FName CategoryName : CategoryNames)
		{
			DetailLayout.HideCategory(CategoryName);
		}

		IDetailCategoryBuilder& StructureCategory = DetailLayout.EditCategory("Structure", LOCTEXT("VariableCategory", "Variables"));
		Layout = MakeShareable(new FPropertyInterfaceLayout(SharedThis(this)));
		StructureCategory.AddCustomBuilder(Layout.ToSharedRef());
	}
}

void FPropertyInterfaceDetails::PostUndo(bool bSuccess)
{
	if (Layout.IsValid())
	{
		Layout->OnChanged();
	}
}

void FPropertyInterfaceDetails::PostRedo(bool bSuccess)
{
	if (Layout.IsValid())
	{
		Layout->OnChanged();
	}
}

/** FStructureEditorUtils::INotifyOnStructChanged */
/* TODOYO
void FPropertyInterfaceDetails::PostChange(const class UUserDefinedStruct* Struct, FStructureEditorUtils::EStructureEditorChangeInfo Info)
{
	if (Struct && (GetUserDefinedStruct() == Struct))
	{
		if (Layout.IsValid())
		{
			Layout->OnChanged();
		}
	}
}

WidgetTemplatesView->SetItemExpansion(ViewModel, true);
*/

}

#undef LOCTEXT_NAMESPACE
