// Copyright Epic Games, Inc. All Rights Reserved.

#include "Customizations/Graph/MovieJobVariableAssignmentsDetails.h"

#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "StructUtils/PropertyBag.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieJobVariableAssignmentsDetails)

#define LOCTEXT_NAMESPACE "MovieJobVariableAssignmentsDetails"

namespace UE::MovieRenderPipelineEditor::Private
{
	bool IsOverrideEnabledInAllBags(const TSharedPtr<IPropertyHandle>& InBagProperty, const FName InOverrideToggleName)
	{
		if (!InBagProperty.IsValid() || !InBagProperty->IsValidHandle())
		{
			return false;
		}

		bool bIsEnabledInAllBags = true;
		int32 NumBags = 0;
		InBagProperty->EnumerateConstRawData([InOverrideToggleName, &bIsEnabledInAllBags, &NumBags](const void* RawData, const int32 DataIndex, const int32 NumDatas)
		{
			++NumBags;
			if (!RawData)
			{
				bIsEnabledInAllBags = false;
				return false;
			}

			const TValueOrError<bool, EPropertyBagResult> IsEnabledResult = static_cast<const FInstancedPropertyBag*>(RawData)->GetValueBool(InOverrideToggleName);
			bIsEnabledInAllBags = IsEnabledResult.HasValue() && IsEnabledResult.GetValue();

			return bIsEnabledInAllBags;
		});

		return bIsEnabledInAllBags && (NumBags > 0);
	}

	void SetOverrideEnabledInAllBags(const TSharedPtr<IPropertyHandle>& InBagProperty, const FName InOverrideToggleName, const bool bInIsEnabled)
	{
		if (!InBagProperty.IsValid() || !InBagProperty->IsValidHandle())
		{
			return;
		}

		const FScopedTransaction Transaction(LOCTEXT("SetVariableOverrideEnableState", "Set Variable Override Enable State"));

		InBagProperty->NotifyPreChange();
		InBagProperty->EnumerateRawData([InOverrideToggleName, bInIsEnabled](void* RawData, const int32 DataIndex, const int32 NumDatas)
		{
			if (FInstancedPropertyBag* Bag = static_cast<FInstancedPropertyBag*>(RawData))
			{
				Bag->SetValueBool(InOverrideToggleName, bInIsEnabled);
			}

			return true;
		});
		InBagProperty->NotifyPostChange(EPropertyChangeType::ValueSet);
		InBagProperty->NotifyFinishedChangingProperties();
	}
}

FMovieJobVariableAssignmentsInstanceDataDetails::FMovieJobVariableAssignmentsInstanceDataDetails(const FConstructParams& InConstructParams)
	: FPropertyBagInstanceDataDetails(InConstructParams)
	, BagProperty(InConstructParams.BagStructProperty)
{
}

void FMovieJobVariableAssignmentsInstanceDataDetails::OnChildRowAdded(IDetailPropertyRow& ChildRow)
{
	FPropertyBagInstanceDataDetails::OnChildRowAdded(ChildRow);

	static const FName EditConditionMetaDataKey("EditCondition");

	const TSharedPtr<IPropertyHandle> ChildProperty = ChildRow.GetPropertyHandle();
	const FProperty* Property = ChildProperty.IsValid() ? ChildProperty->GetProperty() : nullptr;
	if (!Property || !Property->HasMetaData(EditConditionMetaDataKey))
	{
		return;
	}

	// The stock inline toggle evaluates to "met" when the selected bags differ, and toggling it then flips each bag based on the ones before
	// it, which can leave the bags with differing states again. Drive the toggle here instead so that a click always gives every bag the
	// same state.
	const FName OverrideToggleName(Property->GetMetaData(EditConditionMetaDataKey));
	const TWeakPtr<IPropertyHandle> WeakBagProperty = BagProperty;
	ChildRow.EditCondition(
		TAttribute<bool>::CreateLambda([WeakBagProperty, OverrideToggleName]()
		{
			return UE::MovieRenderPipelineEditor::Private::IsOverrideEnabledInAllBags(WeakBagProperty.Pin(), OverrideToggleName);
		}),
		FOnBooleanValueChanged::CreateLambda([WeakBagProperty, OverrideToggleName](const bool bIsEnabled)
		{
			UE::MovieRenderPipelineEditor::Private::SetOverrideEnabledInAllBags(WeakBagProperty.Pin(), OverrideToggleName, bIsEnabled);
		}));
}

TSharedRef<FPropertyBagInstanceDataDetails> UMovieJobVariableAssignmentsDetailsExtension::CreateInstanceDataDetails(const FPropertyBagInstanceDataDetails::FConstructParams& InConstructParams) const
{
	return MakeShared<FMovieJobVariableAssignmentsInstanceDataDetails>(InConstructParams);
}

#undef LOCTEXT_NAMESPACE
