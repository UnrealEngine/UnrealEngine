// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SObjectTrackingFilterPanel.h"

#include "IObjectTrackingProvider.h"
#include "Styling/AppStyle.h"
#include "ViewModels/ObjectTrackingSpatialPlotViewExtender.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SObjectTrackingCategoryCustomization.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SObjectTrackingFilterPanel"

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
		[
			SAssignNew(PropertyContainer, SVerticalBox)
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

	// Rebuild only when the actual set of categories/event types changes (not every frame as objects move).
	const uint32 FilterSetSerial = Extender->GetFilterSetSerial();
	if (FilterSetSerial != CachedFilterSetSerial)
	{
		RebuildDynamicFilters();
	}
}

void SObjectTrackingFilterPanel::RebuildDynamicFilters()
{
	if (!CategoryContainer.IsValid() || !EventContainer.IsValid() || !PropertyContainer.IsValid())
	{
		return;
	}

	CategoryContainer->ClearChildren();
	EventContainer->ClearChildren();
	PropertyContainer->ClearChildren();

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

	int32 PropertyKeyCount = 0;
	Extender->EnumeratePropertyKeys([this, &PropertyKeyCount](const FString& Key, const TArray<FString>& Values, bool bTooManyValues)
	{
		++PropertyKeyCount;
		PropertyContainer->AddSlot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 2.0f)
		[
			SNew(STextBlock).Text(FText::FromString(Key))
		];

		if (bTooManyValues)
		{
			// Without checkboxes, values hidden before the key crossed the limit couldn't be shown again.
			Extender->SetAllPropertyValuesVisible(Key);

			PropertyContainer->AddSlot()
			.AutoHeight()
			.Padding(36.0f, 2.0f, 4.0f, 2.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("TooManyPropertyValues", "(too many values to filter)"))
				.ToolTipText(FText::Format(
					LOCTEXT("TooManyPropertyValuesTooltip", "This property has more than {0} distinct values. Values are still shown in tooltips."),
					FText::AsNumber(IObjectTrackingProvider::MaxFilterableValuesPerKey)))
				.IsEnabled(false)
			];
			return;
		}

		for (const FString& Value : Values)
		{
			PropertyContainer->AddSlot()
			.AutoHeight()
			.Padding(36.0f, 2.0f, 4.0f, 2.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this, Key, Value]()
				{
					return Extender->IsPropertyValueVisible(Key, Value) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, Key, Value](ECheckBoxState InState)
				{
					Extender->SetPropertyValueVisible(Key, Value, InState == ECheckBoxState::Checked);
				})
				[
					SNew(STextBlock).Text(FText::FromString(Value))
				]
			];
		}
	});

	if (PropertyKeyCount == 0)
	{
		PropertyContainer->AddSlot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 2.0f)
		[
			SNew(STextBlock).Text(LOCTEXT("NoProperties", "(none yet)")).IsEnabled(false)
		];
	}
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
