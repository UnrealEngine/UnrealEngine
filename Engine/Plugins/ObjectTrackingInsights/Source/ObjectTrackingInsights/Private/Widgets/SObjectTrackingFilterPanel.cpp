// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SObjectTrackingFilterPanel.h"

#include "Features/IModularFeatures.h"
#include "Insights/SpatialProfiler/ISpatialPlotViewExtender.h"
#include "ViewModels/ObjectTrackingSpatialPlotViewExtender.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SObjectTrackingFilterPanel"

void SObjectTrackingFilterPanel::Construct(const FArguments& InArgs)
{
	// Capture only the layer name; the extender itself is resolved live on demand (see ResolveExtender).
	ExtenderLayerName = InArgs._Extender ? InArgs._Extender->GetLayerName() : FName();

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
	];

	RebuildDynamicFilters();
}

void SObjectTrackingFilterPanel::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (FObjectTrackingSpatialPlotViewExtender* Extender = ResolveExtender())
	{
		// Rebuild only when the actual set of categories/event types changes (not every frame as objects move).
		const uint32 FilterSetSerial = Extender->GetFilterSetSerial();
		if (FilterSetSerial != CachedFilterSetSerial)
		{
			RebuildDynamicFilters();
		}
	}
}

FObjectTrackingSpatialPlotViewExtender* SObjectTrackingFilterPanel::ResolveExtender() const
{
	if (ExtenderLayerName.IsNone())
	{
		return nullptr;
	}

	using namespace UE::Insights::SpatialProfiler;
	const TArray<ISpatialPlotViewExtender*> Extenders = IModularFeatures::Get().GetModularFeatureImplementations<ISpatialPlotViewExtender>(SpatialPlotViewExtenderFeatureName);
	for (ISpatialPlotViewExtender* Extender : Extenders)
	{
		if (Extender && Extender->GetLayerName() == ExtenderLayerName)
		{
			// Layer names are unique across registered extenders, so this is our concrete type.
			return static_cast<FObjectTrackingSpatialPlotViewExtender*>(Extender);
		}
	}
	return nullptr;
}

void SObjectTrackingFilterPanel::RebuildDynamicFilters()
{
	if (!CategoryContainer.IsValid() || !EventContainer.IsValid())
	{
		return;
	}

	CategoryContainer->ClearChildren();
	EventContainer->ClearChildren();

	FObjectTrackingSpatialPlotViewExtender* Extender = ResolveExtender();

	int32 CategoryCount = 0;
	if (Extender)
	{
		CachedFilterSetSerial = Extender->GetFilterSetSerial();

		Extender->EnumerateCategories([this, &CategoryCount](const FString& Category)
		{
			++CategoryCount;
			CategoryContainer->AddSlot()
			.AutoHeight()
			.Padding(20.0f, 2.0f, 4.0f, 2.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this, Category]()
				{
					FObjectTrackingSpatialPlotViewExtender* E = ResolveExtender();
					return (E && E->IsCategoryVisible(Category)) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, Category](ECheckBoxState InState)
				{
					if (FObjectTrackingSpatialPlotViewExtender* E = ResolveExtender())
					{
						E->SetCategoryVisible(Category, InState == ECheckBoxState::Checked);
					}
				})
				[
					SNew(STextBlock).Text(FText::FromString(Category))
				]
			];
		});
	}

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
	if (Extender)
	{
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
					FObjectTrackingSpatialPlotViewExtender* E = ResolveExtender();
					return (E && E->IsEventTypeVisible(EventType)) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, EventType](ECheckBoxState InState)
				{
					if (FObjectTrackingSpatialPlotViewExtender* E = ResolveExtender())
					{
						E->SetEventTypeVisible(EventType, InState == ECheckBoxState::Checked);
					}
				})
				[
					SNew(STextBlock).Text(FText::FromString(EventType))
				]
			];
		});
	}

	if (EventCount == 0)
	{
		EventContainer->AddSlot()
		.AutoHeight()
		.Padding(20.0f, 2.0f, 4.0f, 2.0f)
		[
			SNew(STextBlock).Text(LOCTEXT("NoEvents", "(none yet)")).IsEnabled(false)
		];
	}
}

ECheckBoxState SObjectTrackingFilterPanel::GetShowTrailsState() const
{
	FObjectTrackingSpatialPlotViewExtender* Extender = ResolveExtender();
	return (Extender && Extender->GetShowTrails()) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SObjectTrackingFilterPanel::OnShowTrailsChanged(ECheckBoxState InState)
{
	if (FObjectTrackingSpatialPlotViewExtender* Extender = ResolveExtender())
	{
		Extender->SetShowTrails(InState == ECheckBoxState::Checked);
	}
}

bool SObjectTrackingFilterPanel::IsTrailLengthEnabled() const
{
	FObjectTrackingSpatialPlotViewExtender* Extender = ResolveExtender();
	return Extender && Extender->GetShowTrails();
}

float SObjectTrackingFilterPanel::GetTrailLength() const
{
	FObjectTrackingSpatialPlotViewExtender* Extender = ResolveExtender();
	return Extender ? Extender->GetTrailLengthSeconds() : 0.0f;
}

void SObjectTrackingFilterPanel::OnTrailLengthChanged(float InValue)
{
	if (FObjectTrackingSpatialPlotViewExtender* Extender = ResolveExtender())
	{
		Extender->SetTrailLengthSeconds(InValue);
	}
}

#undef LOCTEXT_NAMESPACE
