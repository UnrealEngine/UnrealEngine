// Copyright Epic Games, Inc. All Rights Reserved.

#include "FlattenedConstraintDetailCustomization.h"

#include "ConstraintsManager.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "PropertyHandle.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

#define LOCTEXT_NAMESPACE "FlattenedConstraintDetails"

namespace UE::ControlRigEditor
{
TSharedRef<IDetailCustomization> FFlattenedConstraintDetailCustomization::MakeInstance()
{
	return MakeShared<FFlattenedConstraintDetailCustomization>();
}

void FFlattenedConstraintDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);
	if (Objects.IsEmpty() || !Objects[0].IsValid())
	{
		return;
	}

	IDetailCategoryBuilder& TargetCategory = DetailBuilder.EditCategory(
		"ConstraintOptions", LOCTEXT("ConstraintOptions", "Constraint Options")
		);

	// Properties that should not be displayed at all in the creation form.
	const TSet<FName> HiddenProperties =
	{
		GET_MEMBER_NAME_CHECKED(UTickableConstraint, Active)
	};

	// Re-base every editable property into the single target category. Adding a property to a custom
	// category claims it, so it no longer appears under its originally-declared category.
	for (TFieldIterator<FProperty> It(Objects[0]->GetClass()); It; ++It)
	{
		const FProperty* Property = *It;
		if (!Property->HasAnyPropertyFlags(CPF_Edit))
		{
			continue;
		}

		const TSharedRef<IPropertyHandle> PropertyHandle = DetailBuilder.GetProperty(Property->GetFName());
		if (!PropertyHandle->IsValidHandle())
		{
			continue;
		}

		// Not re-basing an editable property leaves it visible under its original category, so hide it explicitly.
		if (HiddenProperties.Contains(Property->GetFName()))
		{
			DetailBuilder.HideProperty(PropertyHandle);
			continue;
		}

		TargetCategory.AddProperty(PropertyHandle);
	}
}
}

#undef LOCTEXT_NAMESPACE