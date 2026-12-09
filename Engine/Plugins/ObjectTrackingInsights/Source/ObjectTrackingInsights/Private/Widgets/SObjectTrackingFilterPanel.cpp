// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SObjectTrackingFilterPanel.h"

#include "Algo/Count.h"
#include "Framework/Application/SlateApplication.h"
#include "IObjectTrackingProvider.h"
#include "Styling/AppStyle.h"
#include "ViewModels/ObjectTrackingSpatialPlotViewExtender.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SObjectTrackingCategoryCustomization.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SObjectTrackingFilterPanel"

namespace UE::ObjectTrackingInsights::Private
{
	// Minimum time between re-sorts by count (e.g. while scrubbing), so rows don't jump every frame.
	constexpr double MinPropertyResortInterval = 0.25;

	/**
	 * Value labels for one key. A namespace-like prefix (up to the last ':', else the last '.') is dropped when what follows,
	 * after spaces, starts like an identifier, so "12:30:15", "1.5" and "X=1.0 Y=2.5" keep their full text. The full value
	 * is kept when the short label would be ambiguous.
	 */
	TArray<FString> MakePropertyValueDisplayNames(const TConstArrayView<const TCHAR*> InValues)
	{
		TArray<FString> Labels;
		Labels.Reserve(InValues.Num());
		for (const TCHAR* const RawValue : InValues)
		{
			const FStringView Value(RawValue);
			int32 SeparatorIndex = INDEX_NONE;
			if (!Value.FindLastChar(TEXT(':'), SeparatorIndex))
			{
				Value.FindLastChar(TEXT('.'), SeparatorIndex);
			}
			const FStringView Label = Value.Mid(SeparatorIndex + 1).TrimStart();
			const bool bHasPrefix = SeparatorIndex > 0 && !Label.IsEmpty() && (FChar::IsAlpha(Label[0]) || Label[0] == TEXT('_'));
			Labels.Emplace(bHasPrefix ? Label : Value);
		}

		// Full values are distinct, so restoring them can't create new collisions.
		TMap<FString, int32> LabelCounts;
		for (const FString& Label : Labels)
		{
			++LabelCounts.FindOrAdd(Label);
		}
		for (int32 Index = 0; Index < Labels.Num(); ++Index)
		{
			if (LabelCounts[Labels[Index]] > 1)
			{
				Labels[Index] = InValues[Index];
			}
		}
		return Labels;
	}
}

void SObjectTrackingFilterPanel::Construct(const FArguments& InArgs)
{
	// Extender is kept as a raw pointer. It lives as long as the module is loaded, and Insights doesn't unload modules until shutdown.
	Extender = InArgs._Extender;
	check(Extender);

	ChildSlot
	[
		SNew(SVerticalBox)

		// Show trails toggle
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SObjectTrackingFilterPanel::GetShowTrailsState)
			.OnCheckStateChanged(this, &SObjectTrackingFilterPanel::OnShowTrailsChanged)
			[
				SNew(STextBlock).Text(LOCTEXT("ShowTrails", "Show movement trails"))
			]
		]

		// Trail length
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 4.0f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(STextBlock).Text(LOCTEXT("TrailLength", "Trail length (s)"))
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SSpinBox<float>)
				.IsEnabled(this, &SObjectTrackingFilterPanel::IsTrailLengthEnabled)
				.MinValue(0.0f)
				.MaxValue(120.0f)
				.MinSliderValue(0.0f)
				.MaxSliderValue(60.0f)
				.Value(this, &SObjectTrackingFilterPanel::GetTrailLength)
				.OnValueChanged(this, &SObjectTrackingFilterPanel::OnTrailLengthChanged)
			]
		]

		// Categories section
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f, 8.0f, 4.0f, 2.0f)
		[
			SNew(STextBlock).Text(LOCTEXT("CategoriesHeader", "Categories"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(CategoryContainer, SVerticalBox)
		]

		// Events section
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f, 8.0f, 4.0f, 2.0f)
		[
			SNew(STextBlock).Text(LOCTEXT("EventsHeader", "Events"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(EventContainer, SVerticalBox)
		]

		// Properties section
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f, 8.0f, 4.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("PropertiesHeader", "Properties"))
			.ToolTipText(LOCTEXT("PropertiesHeaderTooltip", "Hide objects whose current value of a property is unchecked"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 2.0f)
		[
			SNew(SSearchBox)
			.HintText(LOCTEXT("PropertySearchHint", "Search properties"))
			.ToolTipText(LOCTEXT("PropertySearchTooltip", "Only show property keys and values containing this text"))
			.OnTextChanged_Lambda([this](const FText& InText)
			{
				PropertySearchText = InText.ToString().TrimStartAndEnd();
				RefreshPropertyTree();
			})
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 2.0f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("ShowEmptyPropertyValuesTooltip", "Also list values that no object in a visible category has right now"))
				.IsChecked_Lambda([this]()
				{
					return bShowEmptyPropertyValues ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](const ECheckBoxState InState)
				{
					bShowEmptyPropertyValues = InState == ECheckBoxState::Checked;
					RefreshPropertyTree();
				})
				[
					SNew(STextBlock).Text(LOCTEXT("ShowEmptyPropertyValues", "Show empty"))
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(LOCTEXT("PropertyValueSortTooltip", "Sort values by their current object count, or by name"))
				.Text_Lambda([this]()
				{
					return bSortPropertyValuesByCount
						? LOCTEXT("PropertyValueSortByCount", "Sort: Count")
						: LOCTEXT("PropertyValueSortByName", "Sort: Name");
				})
				.OnClicked_Lambda([this]()
				{
					bSortPropertyValuesByCount = !bSortPropertyValuesByCount;
					RefreshPropertyTree();
					return FReply::Handled();
				})
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text_Lambda([this]()
			{
				return PropertyKeyItems.IsEmpty()
					? LOCTEXT("NoProperties", "(none yet)")
					: LOCTEXT("NoMatchingProperties", "(no matching properties)");
			})
			.Visibility_Lambda([this]()
			{
				return ListedPropertyKeyItems.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.IsEnabled(false)
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.Padding(16.0f, 2.0f, 4.0f, 2.0f)
		[
			SAssignNew(PropertyTree, STreeView<FPropertyItemPtr>)
			.TreeItemsSource(&ListedPropertyKeyItems)
			.OnGenerateRow(this, &SObjectTrackingFilterPanel::OnGeneratePropertyRow)
			.OnGetChildren_Lambda([](const FPropertyItemPtr InItem, TArray<FPropertyItemPtr>& OutChildren)
			{
				OutChildren = InItem->ListedValues;
			})
			.SelectionMode(ESelectionMode::None)
		]

		// Reset all per-category render customizations.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Left)
		.Padding(4.0f, 12.0f, 4.0f, 4.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("ResetCustomizations", "Reset all customizations"))
			.ToolTipText(LOCTEXT("ResetCustomizationsTooltip", "Reset every category's render customization back to its default"))
			.OnClicked_Lambda([this]()
			{
				Extender->ResetAllCategoryRenderSettings();
				return FReply::Handled();
			})
		]
	];

	RebuildDynamicFilters();
}

void SObjectTrackingFilterPanel::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// The property items hold session strings: drop them with their session, even if the next one reaches the same filter-set
	// serial, rather than match the new strings to them by address.
	const uint32 SessionSerial = Extender->GetSessionSerial();
	if (SessionSerial != CachedSessionSerial)
	{
		CachedSessionSerial = SessionSerial;
		PropertyKeyItems.Reset();
		RebuildDynamicFilters();
	}
	// Rebuild only when the actual set of categories/event types changes (not every frame as objects move).
	else if (Extender->GetFilterSetSerial() != CachedFilterSetSerial)
	{
		RebuildDynamicFilters();
	}
	// The listed values and their order follow the counts, which change as the time cursor moves.
	else if (InCurrentTime - LastPropertyTreeRefreshTime >= UE::ObjectTrackingInsights::Private::MinPropertyResortInterval)
	{
		RefreshPropertyTree();
	}
}

void SObjectTrackingFilterPanel::RebuildDynamicFilters()
{
	if (!CategoryContainer.IsValid() || !EventContainer.IsValid() || !PropertyTree.IsValid())
	{
		return;
	}

	CategoryContainer->ClearChildren();
	EventContainer->ClearChildren();

	int32 CategoryCount = 0;
	CachedFilterSetSerial = Extender->GetFilterSetSerial();

	Extender->EnumerateCategories([this, &CategoryCount](const FString& Category)
	{
		++CategoryCount;
		CategoryContainer->AddSlot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 2.0f)
		[
			SNew(SHorizontalBox)

			// Visibility toggle + category name.
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this, Category]()
				{
					return Extender->IsCategoryVisible(Category) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, Category](ECheckBoxState InState)
				{
					Extender->SetCategoryVisible(Category, InState == ECheckBoxState::Checked);
				})
				[
					SNew(STextBlock).Text(FText::FromString(Category))
				]
			]

			// Render customization (pencil) button.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SComboButton)
				.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
				.HasDownArrow(false)
				.ToolTipText(LOCTEXT("CustomizeCategoryTooltip", "Customize how this category is rendered"))
				.OnGetMenuContent_Lambda([this, Category]()
				{
					return SNew(SObjectTrackingCategoryCustomization)
						.Extender(Extender)
						.Category(Category);
				})
				.ButtonContent()
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Edit"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		];
	});

	if (CategoryCount == 0)
	{
		CategoryContainer->AddSlot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 2.0f)
		[
			SNew(STextBlock).Text(LOCTEXT("NoCategories", "(none yet)")).IsEnabled(false)
		];
	}

	int32 EventCount = 0;
	Extender->EnumerateEventTypes([this, &EventCount](const FString& EventType)
	{
		++EventCount;
		EventContainer->AddSlot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 2.0f)
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([this, EventType]()
			{
				return Extender->IsEventTypeVisible(EventType) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this, EventType](ECheckBoxState InState)
			{
				Extender->SetEventTypeVisible(EventType, InState == ECheckBoxState::Checked);
			})
			[
				SNew(STextBlock).Text(FText::FromString(EventType))
			]
		];
	});

	if (EventCount == 0)
	{
		EventContainer->AddSlot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 2.0f)
		[
			SNew(STextBlock).Text(LOCTEXT("NoEvents", "(none yet)")).IsEnabled(false)
		];
	}

	SyncPropertyItems();
	RefreshPropertyTree();
}

void SObjectTrackingFilterPanel::SyncPropertyItems()
{
	const TArray<FPropertyItemPtr> PreviousKeyItems = MoveTemp(PropertyKeyItems);

	Extender->EnumeratePropertyKeys(
		[this, &PreviousKeyItems](const TCHAR* const Key, const TConstArrayView<const TCHAR*> Values, const bool bTooManyValues)
	{
		const FPropertyItemPtr* const PreviousKeyItem = PreviousKeyItems.FindByPredicate([Key](const FPropertyItemPtr& InKeyItem)
		{
			return InKeyItem->Key == Key;
		});
		const FPropertyItemPtr KeyItem = PreviousKeyItem ? *PreviousKeyItem : MakeShared<FPropertyItem>();
		if (!PreviousKeyItem)
		{
			KeyItem->Key = Key;
			PropertyTree->SetItemExpansion(KeyItem, true);
		}

		KeyItem->bTooManyValues = bTooManyValues;
		if (bTooManyValues)
		{
			// Without checkboxes, values hidden before the key crossed the limit couldn't be shown again.
			Extender->SetAllPropertyValuesVisible(Key);
		}

		// Rebuilt each sync: a new value can change the others' labels. Values is empty when there are too many.
		const TArray<FString> DisplayNames = UE::ObjectTrackingInsights::Private::MakePropertyValueDisplayNames(Values);
		KeyItem->AllValues.Reset();
		for (int32 ValueIndex = 0; ValueIndex < Values.Num(); ++ValueIndex)
		{
			KeyItem->AllValues.Add(MakeShared<FPropertyItem>(FPropertyItem{ Key, Values[ValueIndex], DisplayNames[ValueIndex], KeyItem }));
		}

		PropertyKeyItems.Add(KeyItem);
	});

	// Labels and "too many values" states may have changed: regenerate the rows rather than binding them to attributes.
	PropertyTree->RebuildList();
}

void SObjectTrackingFilterPanel::RefreshPropertyTree()
{
	LastPropertyTreeRefreshTime = FSlateApplication::Get().GetCurrentTime();

	const auto MatchesSearch = [this](const TCHAR* const InText)
	{
		return PropertySearchText.IsEmpty() || FCString::Stristr(InText, *PropertySearchText) != nullptr;
	};

	ListedPropertyKeyItems.Reset();
	for (const FPropertyItemPtr& KeyItem : PropertyKeyItems)
	{
		// A matching key lists all its values; otherwise only the matching values are listed.
		const bool bKeyMatches = MatchesSearch(KeyItem->Key);

		KeyItem->ListedValues.Reset();
		for (const FPropertyItemPtr& ValueItem : KeyItem->AllValues)
		{
			if ((bKeyMatches || MatchesSearch(ValueItem->Value))
				&& (bShowEmptyPropertyValues || Extender->GetCurrentPropertyValueObjectCount(KeyItem->Key, ValueItem->Value) > 0))
			{
				KeyItem->ListedValues.Add(ValueItem);
			}
		}

		const bool bKeyHasObjects = Extender->GetCurrentPropertyKeyObjectCount(KeyItem->Key) > 0;
		if (KeyItem->ListedValues.IsEmpty() && !(bKeyMatches && (bShowEmptyPropertyValues || bKeyHasObjects)))
		{
			continue;
		}

		KeyItem->ListedValues.StableSort([this](const FPropertyItemPtr& InA, const FPropertyItemPtr& InB)
		{
			if (bSortPropertyValuesByCount)
			{
				const uint32 CountA = Extender->GetCurrentPropertyValueObjectCount(InA->Key, InA->Value);
				const uint32 CountB = Extender->GetCurrentPropertyValueObjectCount(InB->Key, InB->Value);
				if (CountA != CountB)
				{
					return CountA > CountB;
				}
			}
			return InA->DisplayName.Compare(InB->DisplayName, ESearchCase::IgnoreCase) < 0;
		});

		ListedPropertyKeyItems.Add(KeyItem);
	}

	PropertyTree->RequestTreeRefresh();
}

TSharedRef<ITableRow> SObjectTrackingFilterPanel::OnGeneratePropertyRow(const FPropertyItemPtr InItem, const TSharedRef<STableViewBase>& InOwnerTable)
{
	// Counts are attributes, so scrubbing updates them without regenerating the rows.
	const auto MakeRow = [&InOwnerTable](const TSharedRef<SWidget>& InContent, TAttribute<FText>&& InObjectCount) -> TSharedRef<ITableRow>
	{
		return SNew(STableRow<FPropertyItemPtr>, InOwnerTable)
		.Padding(FMargin(0.0f, 2.0f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				InContent
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(MoveTemp(InObjectCount))
				.ToolTipText(LOCTEXT("ObjectCountTooltip", "Number of objects at the current time, in visible categories"))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		];
	};

	if (InItem->IsKey())
	{
		const FText KeyText = FText::FromString(InItem->Key);
		const FText KeyLabel = InItem->bTooManyValues
			? FText::Format(LOCTEXT("TooManyPropertyValuesKey", "{0} (too many values to filter)"), KeyText)
			: KeyText;
		const FText KeyToolTip = InItem->bTooManyValues
			? FText::Format(
				LOCTEXT("TooManyPropertyValuesTooltip", "This property has more than {0} distinct values. Values are still shown in tooltips."),
				FText::AsNumber(IObjectTrackingProvider::MaxFilterableValuesPerKey))
			: FText::GetEmpty();

		const TSharedRef<SWidget> KeyContent = SNew(SHorizontalBox)

			// Show / hide all listed values. Separate from the key name so clicking the name doesn't toggle it.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("ShowAllPropertyValuesTooltip", "Show or hide the listed values of this property"))
				.Visibility(InItem->bTooManyValues ? EVisibility::Collapsed : EVisibility::Visible)
				.IsChecked_Lambda([this, InItem]()
				{
					const int32 NumVisible = Algo::CountIf(InItem->ListedValues, [this](const FPropertyItemPtr& InValueItem)
					{
						return Extender->IsPropertyValueVisible(InValueItem->Key, InValueItem->Value);
					});
					return NumVisible == InItem->ListedValues.Num() ? ECheckBoxState::Checked
						: NumVisible == 0 ? ECheckBoxState::Unchecked
						: ECheckBoxState::Undetermined;
				})
				.OnCheckStateChanged_Lambda([this, InItem](const ECheckBoxState InState)
				{
					for (const FPropertyItemPtr& ValueItem : InItem->ListedValues)
					{
						Extender->SetPropertyValueVisible(ValueItem->Key, ValueItem->Value, InState == ECheckBoxState::Checked);
					}
				})
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(KeyLabel)
				.ToolTipText(KeyToolTip)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			];

		return MakeRow(KeyContent, TAttribute<FText>::CreateLambda([this, InItem]()
		{
			return FText::AsNumber(Extender->GetCurrentPropertyKeyObjectCount(InItem->Key));
		}));
	}

	// Indented past the key's checkbox, so values sit under the key name rather than before it.
	const TSharedRef<SWidget> ValueContent = SNew(SBox)
		.Padding(FMargin(12.0f, 0.0f, 0.0f, 0.0f))
		[
			SNew(SCheckBox)
			// Constrain the label to the slot so its ellipsis applies before the object count.
			.CheckBoxContentUsesAutoWidth(false)
			.IsChecked_Lambda([this, InItem]()
			{
				return Extender->IsPropertyValueVisible(InItem->Key, InItem->Value) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this, InItem](const ECheckBoxState InState)
			{
				const FPropertyItemPtr KeyItem = InItem->KeyItem.Pin();
				if (FSlateApplication::Get().GetModifierKeys().IsControlDown() && KeyItem)
				{
					// Show only this value, across every value of the key including those not listed.
					for (const FPropertyItemPtr& ValueItem : KeyItem->AllValues)
					{
						Extender->SetPropertyValueVisible(ValueItem->Key, ValueItem->Value, ValueItem == InItem);
					}
				}
				else
				{
					Extender->SetPropertyValueVisible(InItem->Key, InItem->Value, InState == ECheckBoxState::Checked);
				}
			})
			[
				SNew(STextBlock)
				.Text(FText::FromString(InItem->DisplayName))
				.ToolTipText(FText::Format(
					LOCTEXT("PropertyValueTooltip", "{0}\n\nCtrl+click to show only this value."), FText::FromString(InItem->Value)))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.ColorAndOpacity_Lambda([this, InItem]()
				{
					return Extender->GetCurrentPropertyValueObjectCount(InItem->Key, InItem->Value) > 0
						? FSlateColor::UseForeground()
						: FSlateColor::UseSubduedForeground();
				})
			]
		];

	return MakeRow(ValueContent, TAttribute<FText>::CreateLambda([this, InItem]()
	{
		return FText::AsNumber(Extender->GetCurrentPropertyValueObjectCount(InItem->Key, InItem->Value));
	}));
}

ECheckBoxState SObjectTrackingFilterPanel::GetShowTrailsState() const
{
	return Extender->GetShowTrails() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SObjectTrackingFilterPanel::OnShowTrailsChanged(ECheckBoxState InState)
{
	Extender->SetShowTrails(InState == ECheckBoxState::Checked);
}

bool SObjectTrackingFilterPanel::IsTrailLengthEnabled() const
{
	return Extender->GetShowTrails();
}

float SObjectTrackingFilterPanel::GetTrailLength() const
{
	return Extender->GetTrailLengthSeconds();
}

void SObjectTrackingFilterPanel::OnTrailLengthChanged(float InValue)
{
	Extender->SetTrailLengthSeconds(InValue);
}

#undef LOCTEXT_NAMESPACE
