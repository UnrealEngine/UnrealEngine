// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SPCGTextureViewportToolbar.h"

#include "DataVisualizations/PCGVisualizationTexture2D.h"

#include "EditorViewportClient.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/ConfigCacheIni.h"
#include "Styling/SlateColor.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SPCGTextureViewportToolbar"

namespace PCGTextureViewportToolbar
{
	FText FilterToText(EPCGTextureFilter Filter)
	{
		switch (Filter)
		{
		case EPCGTextureFilter::Point:
			return LOCTEXT("FilterPoint", "Point");
		case EPCGTextureFilter::Bilinear:
			return LOCTEXT("FilterBilinear", "Bilinear");
		default:
			return FText::GetEmpty();
		}
	}
}

void SPCGTextureViewportToolbar::Construct(const FArguments& InArgs)
{
	ArraySize = FMath::Max(1, InArgs._ArraySize);
	NumMips = FMath::Max(1, InArgs._NumMips);
	Resolution = InArgs._Resolution;
	TextureRHI = InArgs._TextureRHI;
	WeakMaterial = InArgs._WeakMaterial;
	ViewportClient = InArgs._ViewportClient;

	// Single-texture data reports ArraySize == 1 even when it wraps a non-zero slice of a Texture2DArray. Only clamp when the slice selector is actually shown
	// Otherwise preserve the fixed slice so changes rebuild the wrapper from the correct slice instead of snapping to 0.
	CurrentSlice = (ArraySize > 1) ? FMath::Clamp(InArgs._InitialSlice, 0, ArraySize - 1) : InArgs._InitialSlice;
	CurrentMip = 0;

	// Filter defaults to the texture data's own filter, but a persisted viewport preference (once the user has changed it) takes precedence and sticks across sessions.
	CurrentFilter = InArgs._InitialFilter;
	bool bPersistedPoint = false;
	if (GConfig && GConfig->GetBool(TEXT("PCGTextureViewport"), TEXT("bPointSampling"), bPersistedPoint, GEditorPerProjectIni))
	{
		CurrentFilter = bPersistedPoint ? EPCGTextureFilter::Point : EPCGTextureFilter::Bilinear;
	}

	const bool bShowSlice = ArraySize > 1;
	const bool bShowMip = NumMips > 1;

	const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);

	auto AddInfoValue = [&Box](const FText& Value, const FText& Tooltip)
	{
		Box->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f))
		[
			SNew(STextBlock)
			.Text(Value)
			.ToolTipText(Tooltip)
		];
	};

	auto AddSeparator = [&Box]()
	{
		Box->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("InfoSeparator", "|"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
	};

	AddInfoValue(
		FText::FromString(FString::Printf(TEXT("%dx%d"), Resolution.X, Resolution.Y)),
		LOCTEXT("ResolutionInfoTooltip", "Texture resolution (width x height)."));
	AddSeparator();
	AddInfoValue(
		FText::FromString(GetPixelFormatString(InArgs._Format)),
		LOCTEXT("FormatInfoTooltip", "Pixel format of the texture data."));

	// Appends a "<Label> [spinbox] / <Max>" group to the toolbar.
	auto AddSpinBoxGroup = [&Box](const FText& Label, int32 Value, int32 MaxValue, const FText& Tooltip, SSpinBox<int32>::FOnValueChanged OnValueChanged)
	{
		Box->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f))
		[
			SNew(STextBlock)
			.Text(Label)
			.ToolTipText(Tooltip)
		];

		Box->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.MinDesiredWidth(56.0f)
			[
				SNew(SSpinBox<int32>)
				.MinValue(0)
				.MaxValue(MaxValue)
				.MinSliderValue(0)
				.MaxSliderValue(MaxValue)
				.Value(Value)
				.ToolTipText(Tooltip)
				.OnValueChanged(OnValueChanged)
			]
		];

		Box->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(6.0f, 0.0f, 6.0f, 0.0f))
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("MaxFormat", "/ {0}"), FText::AsNumber(MaxValue)))
		];
	};

	if (bShowSlice)
	{
		AddSeparator();
		AddSpinBoxGroup(
			LOCTEXT("SliceLabel", "Slice"),
			CurrentSlice,
			ArraySize - 1,
			LOCTEXT("SliceTooltip", "Which array slice of the texture to display."),
			SSpinBox<int32>::FOnValueChanged::CreateSP(this, &SPCGTextureViewportToolbar::OnSliceValueChanged));
	}

	if (bShowMip)
	{
		AddSeparator();
		AddSpinBoxGroup(
			LOCTEXT("MipLabel", "Mip"),
			CurrentMip,
			NumMips - 1,
			LOCTEXT("MipTooltip", "Which mip level of the texture to display."),
			SSpinBox<int32>::FOnValueChanged::CreateSP(this, &SPCGTextureViewportToolbar::OnMipValueChanged));
	}

	// Filter selector is always available. Defaults to the texture data's own filter.
	FilterOptions = { MakeShared<EPCGTextureFilter>(EPCGTextureFilter::Point), MakeShared<EPCGTextureFilter>(EPCGTextureFilter::Bilinear) };

	TSharedPtr<EPCGTextureFilter> InitialFilterOption = FilterOptions[0];
	for (const TSharedPtr<EPCGTextureFilter>& Option : FilterOptions)
	{
		if (*Option == CurrentFilter)
		{
			InitialFilterOption = Option;
			break;
		}
	}

	const FText FilterTooltip = LOCTEXT("FilterTooltip", "How the texture is sampled when magnified. Point keeps texels crisp; Bilinear smooths between them. Defaults to the texture data's own filter.");

	AddSeparator();

	Box->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(FMargin(0.0f, 0.0f, 6.0f, 0.0f))
	[
		SNew(STextBlock)
		.Text(LOCTEXT("FilterLabel", "Filter"))
		.ToolTipText(FilterTooltip)
	];

	Box->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		SNew(SBox)
		.MinDesiredWidth(72.0f)
		[
			SNew(SComboBox<TSharedPtr<EPCGTextureFilter>>)
			.OptionsSource(&FilterOptions)
			.InitiallySelectedItem(InitialFilterOption)
			.ToolTipText(FilterTooltip)
			.OnGenerateWidget(this, &SPCGTextureViewportToolbar::MakeFilterOptionWidget)
			.OnSelectionChanged(this, &SPCGTextureViewportToolbar::OnFilterSelectionChanged)
			[
				SNew(STextBlock)
				.Text(this, &SPCGTextureViewportToolbar::GetCurrentFilterText)
			]
		]
	];

	ChildSlot
	.VAlign(VAlign_Center)
	.Padding(FMargin(2.0f, 0.0f))
	[
		Box
	];

	// The viewport setup built the initial wrapper from the data's filter; rebuild it now so the persisted filter
	// preference (and the resolved slice/mip) is reflected on first display, not just after the user touches a control.
	ApplySettings();
}

void SPCGTextureViewportToolbar::OnSliceValueChanged(int32 NewSlice)
{
	const int32 ClampedSlice = FMath::Clamp(NewSlice, 0, ArraySize - 1);

	if (ClampedSlice == CurrentSlice)
	{
		return;
	}

	CurrentSlice = ClampedSlice;
	ApplySettings();
}

void SPCGTextureViewportToolbar::OnMipValueChanged(int32 NewMip)
{
	const int32 ClampedMip = FMath::Clamp(NewMip, 0, NumMips - 1);

	if (ClampedMip == CurrentMip)
	{
		return;
	}

	CurrentMip = ClampedMip;
	ApplySettings();
}

void SPCGTextureViewportToolbar::OnFilterSelectionChanged(TSharedPtr<EPCGTextureFilter> NewFilter, ESelectInfo::Type SelectInfo)
{
	if (!NewFilter.IsValid() || *NewFilter == CurrentFilter)
	{
		return;
	}

	CurrentFilter = *NewFilter;

	// Persist as a sticky viewport preference so it carries across sessions.
	if (GConfig)
	{
		GConfig->SetBool(TEXT("PCGTextureViewport"), TEXT("bPointSampling"), CurrentFilter == EPCGTextureFilter::Point, GEditorPerProjectIni);
	}

	ApplySettings();
}

TSharedRef<SWidget> SPCGTextureViewportToolbar::MakeFilterOptionWidget(TSharedPtr<EPCGTextureFilter> InFilter) const
{
	return SNew(STextBlock).Text(InFilter.IsValid() ? PCGTextureViewportToolbar::FilterToText(*InFilter) : FText::GetEmpty());
}

FText SPCGTextureViewportToolbar::GetCurrentFilterText() const
{
	return PCGTextureViewportToolbar::FilterToText(CurrentFilter);
}

void SPCGTextureViewportToolbar::ApplySettings()
{
	UMaterialInstanceDynamic* Material = WeakMaterial.Get();
	if (!Material)
	{
		return;
	}

	// The selected slice/mip is copied out into a plain 2D wrapper texture that the material samples with the chosen filter.
	FPCGVisualizationTexture2DParams VisParams;
	VisParams.TextureRHI = TextureRHI;
	VisParams.Resolution = Resolution;
	VisParams.SliceIndex = static_cast<uint16>(CurrentSlice);
	VisParams.MipIndex = static_cast<uint8>(CurrentMip);
	VisParams.Filter = CurrentFilter;

	UPCGVisualizationTexture2D* NewWrapper = UPCGVisualizationTexture2D::Create(VisParams);
	CurrentWrapper.Reset(NewWrapper);

	Material->SetTextureParameterValue(FName(TEXT("DebugTexture")), NewWrapper);

	if (ViewportClient)
	{
		ViewportClient->Invalidate();
	}
}

#undef LOCTEXT_NAMESPACE
