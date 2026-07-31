// Copyright Epic Games, Inc. All Rights Reserved.

#include "FlattenedConstraintDetailCustomization.h"

#include "ConstraintsManager.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "PropertyHandle.h"
#include "Transform/TransformConstraint.h"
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
	
	// Properties that should be displayed on the top.
	const TSet<FName> PriorityProperties =
	{
		GET_MEMBER_NAME_CHECKED(UTickableTransformConstraint, bDynamicOffset),
		GET_MEMBER_NAME_CHECKED(UTickableTransformConstraint, bMaintainOffset),
		GET_MEMBER_NAME_CHECKED(UTickableTransformConstraint, bUseCurrentOffset)
	};
	for (const FName& PriorityPropertyName : PriorityProperties)
	{
		const TSharedRef<IPropertyHandle> PropertyHandle = DetailBuilder.GetProperty(PriorityPropertyName, UTickableTransformConstraint::StaticClass());
		if (PropertyHandle->IsValidHandle())
		{
			TargetCategory.AddProperty(PropertyHandle);
		}
	}

	// Re-base every remaining editable property into the single target category. Adding a property to a custom
	// category claims it, so it no longer appears under its originally-declared category.
	for (TFieldIterator<FProperty> It(Objects[0]->GetClass()); It; ++It)
	{
		const FProperty* Property = *It;
		if (!Property->HasAnyPropertyFlags(CPF_Edit) || PriorityProperties.Contains(Property->GetFName()))
		{
			continue;
		}

		const TSharedRef<IPropertyHandle> PropertyHandle = DetailBuilder.GetProperty(Property->GetFName(), It.GetStruct());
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