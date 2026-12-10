// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customizations/Graph/MovieJobVariableAssignmentsDetails.h"

#include "Containers/Array.h"
#include "DetailWidgetRow.h"
#include "IDetailPropertyRow.h"
#include "MovieJobVariableAssignmentContainer.h"
#include "MoviePipelineQueue.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/Tuple.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieJobVariableAssignmentsDetails)

#define LOCTEXT_NAMESPACE "MovieJobVariableAssignmentsDetails"

namespace UE::MovieRenderPipelineEditor::Private
{
	namespace VariableAssignmentsDetails
	{
		using FVariableAssignment = TPair<UMovieJobVariableAssignmentContainer*, const UMovieGraphVariable*>;

		/** Gets the containers edited through InPropertyHandle, paired with the graph variable that the property holds the assignment for. */
		TArray<FVariableAssignment> GetVariableAssignments(const TSharedPtr<IPropertyHandle>& InPropertyHandle)
		{
			TArray<FVariableAssignment> VariableAssignments;
			if (!InPropertyHandle.IsValid() || !InPropertyHandle->IsValidHandle())
			{
				return VariableAssignments;
			}

			const FProperty* Property = InPropertyHandle->GetProperty();
			const UPropertyBag* PropertyBag = Property ? Cast<UPropertyBag>(Property->GetOwnerStruct()) : nullptr;
			const FPropertyBagPropertyDesc* PropertyDesc = PropertyBag ? PropertyBag->FindPropertyDescByProperty(Property) : nullptr;
			if (!PropertyDesc)
			{
				return VariableAssignments;
			}

			TArray<UObject*> OuterObjects;
			InPropertyHandle->GetOuterObjects(OuterObjects);
			for (UObject* OuterObject : OuterObjects)
			{
				UMovieJobVariableAssignmentContainer* Container = Cast<UMovieJobVariableAssignmentContainer>(OuterObject);
				const UMovieGraphVariable* Variable = Container ? Container->FindGraphVariableByPropertyName(PropertyDesc->Name) : nullptr;
				if (Variable)
				{
					VariableAssignments.Emplace(Container, Variable);
				}
			}

			return VariableAssignments;
		}

		bool IsOverrideEnabled(UMovieJobVariableAssignmentContainer* InContainer, const UMovieGraphVariable* InVariable)
		{
			bool bIsEnabled = false;
			return InContainer->GetVariableAssignmentEnableState(InVariable, bIsEnabled) && bIsEnabled;
		}

		/** Where the value that renders for a variable comes from, when it isn't the value of the variable's row. */
		enum class ERenderedValueSource : uint8
		{
			/** The graph variable's default value */
			GraphDefault,
			/** The job's enabled override */
			JobOverride,
			/** The shot's enabled override of the primary graph */
			ShotPrimaryGraphOverride,
			/** The shot's enabled override of its own graph, which takes precedence over its override of the primary graph */
			ShotOwnGraphOverride
		};

		/**
		 * Gets where the value of InUsedAssignments comes from, given the assignments that evaluation uses for a variable (see
		 * UMovieJobVariableAssignmentContainer::FindAssignmentsUsedForEvaluation()), or nullptr for the graph variable's default.
		 */
		ERenderedValueSource GetRenderedValueSource(const UMovieJobVariableAssignmentContainer* InUsedAssignments)
		{
			if (!InUsedAssignments)
			{
				return ERenderedValueSource::GraphDefault;
			}

			const UMoviePipelineExecutorShot* Shot = InUsedAssignments->GetTypedOuter<UMoviePipelineExecutorShot>();
			if (!Shot)
			{
				return ERenderedValueSource::JobOverride;
			}

			// A shot's assignments are either its override of the primary graph, or its assignments for its own graph
			constexpr bool bIsForPrimaryOverrides = true;
			return (Shot->FindJobVariableAssignmentsForGraph(InUsedAssignments->GetGraphConfig().Get(), bIsForPrimaryOverrides) == InUsedAssignments)
				? ERenderedValueSource::ShotPrimaryGraphOverride
				: ERenderedValueSource::ShotOwnGraphOverride;
		}

		/**
		 * Returns true if the value of the variable's row in InContainer isn't the value that renders: either the row's override is disabled,
		 * or it's enabled but overridden by the shot's own override (which takes precedence), and the value that renders differs from the
		 * row's. If so, the value that renders, where it comes from, and whether the row's override is enabled are returned via the out
		 * parameters (if provided).
		 */
		bool IsAssignmentValueUnused(UMovieJobVariableAssignmentContainer* InContainer, const UMovieGraphVariable* InVariable,
			FString* OutRenderedValue = nullptr, ERenderedValueSource* OutSource = nullptr, bool* bOutIsOverrideEnabled = nullptr)
		{
			UMovieJobVariableAssignmentContainer* UsedAssignments = InContainer->FindAssignmentsUsedForEvaluation(InVariable);
			if (UsedAssignments == InContainer)
			{
				return false;
			}

			// An enabled override is only unused if one takes precedence over it; otherwise, it's at most briefly out of date (eg, its
			// variable's type changed, and its override is disabled once the assignments are updated)
			const bool bIsOverrideEnabled = IsOverrideEnabled(InContainer, InVariable);
			const ERenderedValueSource Source = GetRenderedValueSource(UsedAssignments);
			if (bIsOverrideEnabled && (Source != ERenderedValueSource::ShotOwnGraphOverride))
			{
				return false;
			}

			// GetValueSerializedString() doesn't modify the variable; it just isn't marked const
			FString RenderedValue = UsedAssignments
				? UsedAssignments->GetValueSerializedString(InVariable)
				: const_cast<UMovieGraphVariable*>(InVariable)->GetValueSerializedString();
			if (InContainer->GetValueSerializedString(InVariable) == RenderedValue)
			{
				return false;
			}

			if (OutRenderedValue)
			{
				*OutRenderedValue = MoveTemp(RenderedValue);
			}

			if (OutSource)
			{
				*OutSource = Source;
			}

			if (bOutIsOverrideEnabled)
			{
				*bOutIsOverrideEnabled = bIsOverrideEnabled;
			}

			return true;
		}
	}

	bool IsVariableAssignmentResetToInheritedVisible(const TSharedPtr<IPropertyHandle>& InPropertyHandle)
	{
		for (const VariableAssignmentsDetails::FVariableAssignment& VariableAssignment : VariableAssignmentsDetails::GetVariableAssignments(InPropertyHandle))
		{
			UMovieJobVariableAssignmentContainer* Container = VariableAssignment.Key;
			const UMovieGraphVariable* Variable = VariableAssignment.Value;
			if (VariableAssignmentsDetails::IsOverrideEnabled(Container, Variable)
				&& (Container->GetValueSerializedString(Variable) != Container->GetInheritedValueSerializedString(Variable)))
			{
				return true;
			}
		}

		return false;
	}

	bool IsVariableAssignmentValueUnused(const TSharedPtr<IPropertyHandle>& InPropertyHandle)
	{
		for (const VariableAssignmentsDetails::FVariableAssignment& VariableAssignment : VariableAssignmentsDetails::GetVariableAssignments(InPropertyHandle))
		{
			if (VariableAssignmentsDetails::IsAssignmentValueUnused(VariableAssignment.Key, VariableAssignment.Value))
			{
				return true;
			}
		}

		return false;
	}

	FText GetUnusedVariableAssignmentValueText(const TSharedPtr<IPropertyHandle>& InPropertyHandle)
	{
		using VariableAssignmentsDetails::ERenderedValueSource;

		// Long values (eg, of structs or arrays) are cut short so the tooltip stays readable
		constexpr int32 MaxValueLength = 80;

		bool bFoundUnusedValue = false;
		bool bFoundUsedValue = false;
		bool bRenderedValuesDiffer = false;
		FString RenderedValue;
		ERenderedValueSource RenderedValueSource = ERenderedValueSource::GraphDefault;
		bool bIsOverrideEnabled = false;
		for (const VariableAssignmentsDetails::FVariableAssignment& VariableAssignment : VariableAssignmentsDetails::GetVariableAssignments(InPropertyHandle))
		{
			FString ContainerRenderedValue;
			ERenderedValueSource ContainerRenderedValueSource = ERenderedValueSource::GraphDefault;
			bool bIsContainerOverrideEnabled = false;
			if (!VariableAssignmentsDetails::IsAssignmentValueUnused(
				VariableAssignment.Key, VariableAssignment.Value, &ContainerRenderedValue, &ContainerRenderedValueSource, &bIsContainerOverrideEnabled))
			{
				bFoundUsedValue = true;
				continue;
			}

			if (!bFoundUnusedValue)
			{
				bFoundUnusedValue = true;
				RenderedValue = MoveTemp(ContainerRenderedValue);
				RenderedValueSource = ContainerRenderedValueSource;
				bIsOverrideEnabled = bIsContainerOverrideEnabled;
			}
			else if ((ContainerRenderedValue != RenderedValue) || (ContainerRenderedValueSource != RenderedValueSource) || (bIsContainerOverrideEnabled != bIsOverrideEnabled))
			{
				bRenderedValuesDiffer = true;
			}
		}

		if (!bFoundUnusedValue)
		{
			return FText::GetEmpty();
		}

		// The value that renders can only be given when it's the same for every selected item
		if (bFoundUsedValue)
		{
			return LOCTEXT("UnusedValueSomeItems", "This value isn't used by some of the selected items, which render with other values instead.");
		}

		if (bRenderedValuesDiffer)
		{
			return LOCTEXT("UnusedValueMultipleRenderedValues", "This value isn't used.\nThe selected items render with other values instead.");
		}

		const FText RenderedValueText = RenderedValue.IsEmpty()
			? LOCTEXT("UnusedValueEmptyRenderedValue", "an empty value")
			: FText::FromString((RenderedValue.Len() > MaxValueLength) ? (RenderedValue.Left(MaxValueLength) + TEXT("...")) : RenderedValue);

		// An enabled override is only unused when the shot's own override takes precedence (see IsAssignmentValueUnused())
		if (bIsOverrideEnabled)
		{
			return FText::Format(LOCTEXT("UnusedValueOverridden", "This override isn't used because the shot's override of its own graph takes precedence.\nRenders with {0}."), RenderedValueText);
		}

		// Whole sentences per source, so that they can be localized as a whole
		switch (RenderedValueSource)
		{
		case ERenderedValueSource::JobOverride:
			return FText::Format(LOCTEXT("UnusedValueJobOverride", "This value isn't used while the override is off.\nRenders with {0} (the job's override)."), RenderedValueText);
		case ERenderedValueSource::ShotPrimaryGraphOverride:
			return FText::Format(LOCTEXT("UnusedValueShotPrimaryGraphOverride", "This value isn't used while the override is off.\nRenders with {0} (the shot's override of the primary graph)."), RenderedValueText);
		case ERenderedValueSource::ShotOwnGraphOverride:
			return FText::Format(LOCTEXT("UnusedValueShotOwnGraphOverride", "This value isn't used while the override is off.\nRenders with {0} (the shot's override of its own graph, which takes precedence)."), RenderedValueText);
		default:
			return FText::Format(LOCTEXT("UnusedValueGraphDefault", "This value isn't used while the override is off.\nRenders with {0} (the graph's default)."), RenderedValueText);
		}
	}

	void ResetVariableAssignmentToInherited(const TSharedPtr<IPropertyHandle>& InPropertyHandle)
	{
		TArray<VariableAssignmentsDetails::FVariableAssignment> VariableAssignments = VariableAssignmentsDetails::GetVariableAssignments(InPropertyHandle);
		VariableAssignments.RemoveAll([](const VariableAssignmentsDetails::FVariableAssignment& VariableAssignment)
		{
			return !VariableAssignmentsDetails::IsOverrideEnabled(VariableAssignment.Key, VariableAssignment.Value);
		});

		if (VariableAssignments.IsEmpty())
		{
			return;
		}

		const FScopedTransaction Transaction(LOCTEXT("ResetVariableOverrideToDefault", "Reset Variable Override to Default"));

		InPropertyHandle->NotifyPreChange();
		for (const VariableAssignmentsDetails::FVariableAssignment& VariableAssignment : VariableAssignments)
		{
			VariableAssignment.Key->Modify();
			VariableAssignment.Key->ResetValueToInherited(VariableAssignment.Value);
		}
		InPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		InPropertyHandle->NotifyFinishedChangingProperties();
	}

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

	// Without this, the stock reset uses the value type's default (false, empty, zero, ...), since the containers' archetype has an empty bag.
	// It's propagated so that the rows of a variable's members or elements (eg, the X of a vector) don't offer the stock reset either; their
	// handles don't hold a variable's assignment, so the reset is hidden for them (the variable's own row resets the whole value).
	constexpr bool bPropagateToChildren = true;
	ChildRow.OverrideResetToDefault(FResetToDefaultOverride::Create(
		FIsResetToDefaultVisible::CreateLambda([](TSharedPtr<IPropertyHandle> PropertyHandle)
		{
			return UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentResetToInheritedVisible(PropertyHandle);
		}),
		FResetToDefaultHandler::CreateLambda([](TSharedPtr<IPropertyHandle> PropertyHandle)
		{
			UE::MovieRenderPipelineEditor::Private::ResetVariableAssignmentToInherited(PropertyHandle);
		}),
		bPropagateToChildren));

	// A disabled override keeps the value it was given, but renders with its inherited value (and a shot's own override can take precedence
	// over its enabled override of the primary graph). Flag rows whose value isn't the one that renders with a dot in front of the name, with
	// a tooltip giving the value that's used. The dot's space is always reserved so the name doesn't shift when it appears.
	if (FDetailWidgetDecl* NameWidgetDecl = ChildRow.CustomNameWidget())
	{
		const TSharedRef<SWidget> NameWidget = NameWidgetDecl->Widget;
		(*NameWidgetDecl)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.FilledCircle"))
				.DesiredSizeOverride(FVector2D(8.f))
				.ColorAndOpacity(FStyleColors::AccentBlue)
				.ToolTipText_Lambda([ChildProperty]()
				{
					return UE::MovieRenderPipelineEditor::Private::GetUnusedVariableAssignmentValueText(ChildProperty);
				})
				.Visibility_Lambda([ChildProperty]()
				{
					// Polled every frame, so this uses the cheaper check; the text is only built when the tooltip is shown
					return UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentValueUnused(ChildProperty)
						? EVisibility::Visible
						: EVisibility::Hidden;
				})
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				NameWidget
			]
		];
	}
}

TSharedRef<FPropertyBagInstanceDataDetails> UMovieJobVariableAssignmentsDetailsExtension::CreateInstanceDataDetails(const FPropertyBagInstanceDataDetails::FConstructParams& InConstructParams) const
{
	return MakeShared<FMovieJobVariableAssignmentsInstanceDataDetails>(InConstructParams);
}

#undef LOCTEXT_NAMESPACE
