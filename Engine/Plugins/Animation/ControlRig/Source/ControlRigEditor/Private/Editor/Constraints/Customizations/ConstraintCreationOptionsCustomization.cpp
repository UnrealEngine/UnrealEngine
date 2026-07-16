// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConstraintCreationOptionsCustomization.h"

#include "Builder/AutoModeNodeBuilder.h"
#include "Builder/ConstraintTypeNodeBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "Editor/Constraints/Data/ConstraintCreationMainOptionsObject.h"
#include "PropertyHandle.h"

#define LOCTEXT_NAMESPACE "ConstraintCreationOptions"

namespace UE::ControlRigEditor
{
TSharedRef<IDetailCustomization> FConstraintCreationOptionsCustomization::MakeInstance(TSharedRef<FConstraintsAutoModeViewModel> InAutoModeViewModel)
{
	return MakeShared<FConstraintCreationOptionsCustomization>(InAutoModeViewModel);
}

FConstraintCreationOptionsCustomization::FConstraintCreationOptionsCustomization(const TSharedRef<FConstraintsAutoModeViewModel>& InAutoModeViewModel)
	: AutoModeViewModel(InAutoModeViewModel)
{
}

void FConstraintCreationOptionsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	// Options is flattened (ShowOnlyInnerProperties), so its members - including Type - appear under the "Options" category.
	const TSharedRef<IPropertyHandle> OptionsHandle =
		DetailBuilder.GetProperty(UControlRig_ConstraintCreationMainOptionsObject::GetOptionsPropertyName());

	IDetailCategoryBuilder& OptionsCategory = DetailBuilder.EditCategory(TEXT("Options"));

	// AutoMode is not a property on the object (it lives in the auto mode view model / settings); inject its buttons.
	OptionsCategory.AddCustomBuilder(MakeShared<FAutoModeNodeBuilder>(AutoModeViewModel));
	
	// Replace the default enum drop-downs with icon-button rows, keeping each row under its original category.
	const TSharedPtr<IPropertyHandle> TypeHandle =
		OptionsHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FControlRig_ConstraintCreationMainOptions, Type));
	if (TypeHandle.IsValid() && TypeHandle->IsValidHandle())
	{
		DetailBuilder.HideProperty(TypeHandle);
		OptionsCategory.AddCustomBuilder(MakeShared<FConstraintTypeNodeBuilder>(TypeHandle));
	}
}
}

#undef LOCTEXT_NAMESPACE