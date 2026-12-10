// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceDetails.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "Editor.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceEditor.h"
#include "PropertyInterfaceLayout.h"
#include "TimerManager.h"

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
	if (UPropertyInterfaceBlueprint* PropertyInterfacePtr = PropertyInterface.Get())
	{
		PropertyInterfacePtr->OnChanged().Remove(BlueprintChangedHandle);
	}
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
		if (UPropertyInterfaceBlueprint* PreviousPropertyInterface = PropertyInterface.Get())
		{
			PreviousPropertyInterface->OnChanged().Remove(BlueprintChangedHandle);
		}

		PropertyInterface = CastChecked<UPropertyInterfaceBlueprint>(Objects[0].Get());

		// Every variable add, remove, rename or retype marks the blueprint as structurally modified, which broadcasts OnChanged,
		// whether the edit comes from this panel, the toolbar or a script.
		BlueprintChangedHandle = PropertyInterface->OnChanged().AddSP(this, &FPropertyInterfaceDetails::OnBlueprintChanged);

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

void FPropertyInterfaceDetails::OnBlueprintChanged(UBlueprint* InBlueprint)
{
	if (bRegenerateLayoutPending || !GEditor)
	{
		return;
	}

	// Deferred: the broadcast fires before Add Variable has set the new variable's metadata,
	// and from the Remove button of a row that the regeneration destroys.
	// Rows also compile when they fix up pin flags, which must not nest inside the compile that broadcast this.
	bRegenerateLayoutPending = true;
	GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateSP(this, &FPropertyInterfaceDetails::RegenerateLayout));
}

void FPropertyInterfaceDetails::RegenerateLayout()
{
	bRegenerateLayoutPending = false;
	if (Layout.IsValid() && PropertyInterface.IsValid())
	{
		Layout->OnChanged();
	}
}

}

#undef LOCTEXT_NAMESPACE
