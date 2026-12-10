// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SObjectTrackingCategoryCustomization.h"

#include "Framework/Application/IMenu.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/AppStyle.h"
#include "ViewModels/ObjectTrackingSpatialPlotViewExtender.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SObjectTrackingCategoryCustomization"

namespace UE::ObjectTrackingInsights::Private
{
	FText ColorModeToText(EObjectTrackingCategoryColorMode InMode)
	{
		switch (InMode)
		{
		case EObjectTrackingCategoryColorMode::Manual:
			return LOCTEXT("ColorMode_Manual", "Custom Color");
		case EObjectTrackingCategoryColorMode::DistanceFromCategory:
			return LOCTEXT("ColorMode_Distance", "Distance from a Category");
		case EObjectTrackingCategoryColorMode::Auto:
		default:
			return LOCTEXT("ColorMode_Category", "Automatic");
		}
	}

	FText ShapeToText(EObjectTrackingMarkerShape InShape)
	{
		switch (InShape)
		{
		case EObjectTrackingMarkerShape::Square:
			return LOCTEXT("Shape_Square", "Square");
		case EObjectTrackingMarkerShape::Circle:
			return LOCTEXT("Shape_Circle", "Circle");
		case EObjectTrackingMarkerShape::None:
		default:
			return LOCTEXT("Shape_None", "None");
		}
	}

	// A labeled row: fixed-width label on the left, content filling the rest.
	TSharedRef<SWidget> MakeLabeledRow(const TAttribute<FText>& InLabel, const TSharedRef<SWidget>& InContent)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(SBox)
				.MinDesiredWidth(120.0f)
				[
					SNew(STextBlock).Text(InLabel)
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				InContent
			];
	}

	// Content of the color picker menu.
	class SColorPickerMenuContent : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SColorPickerMenuContent) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			ChildSlot
			[
				SAssignNew(Border, SBorder)
				.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
				.Padding(16.0f)
			];
		}

		void SetContent(const TSharedRef<SWidget>& InContent)
		{
			Border->SetContent(InContent);
		}

		void SetOnEscape(const FSimpleDelegate& InOnEscape)
		{
			OnEscape = InOnEscape;
		}

		virtual bool SupportsKeyboardFocus() const override
		{
			return true;
		}

		virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
		{
			if (InKeyEvent.GetKey() == EKeys::Escape)
			{
				// Manually handling escape so it can close the ColorPicker and not the entire menu stack
				OnEscape.ExecuteIfBound();
				return FReply::Handled();
			}
			return FReply::Unhandled();
		}

	private:
		TSharedPtr<SBorder> Border;
		FSimpleDelegate OnEscape;
	};
}

void SObjectTrackingCategoryCustomization::Construct(const FArguments& InArgs)
{
	using namespace UE::ObjectTrackingInsights::Private;

	Extender = InArgs._Extender;
	check(Extender);
	Category = InArgs._Category;

	// Color mode options.
	ColorModeOptions.Add(MakeShared<EObjectTrackingCategoryColorMode>(EObjectTrackingCategoryColorMode::Auto));
	ColorModeOptions.Add(MakeShared<EObjectTrackingCategoryColorMode>(EObjectTrackingCategoryColorMode::Manual));
	ColorModeOptions.Add(MakeShared<EObjectTrackingCategoryColorMode>(EObjectTrackingCategoryColorMode::DistanceFromCategory));

	// Marker shape options.
	ShapeOptions.Add(MakeShared<EObjectTrackingMarkerShape>(EObjectTrackingMarkerShape::None));
	ShapeOptions.Add(MakeShared<EObjectTrackingMarkerShape>(EObjectTrackingMarkerShape::Square));
	ShapeOptions.Add(MakeShared<EObjectTrackingMarkerShape>(EObjectTrackingMarkerShape::Circle));

	const FObjectTrackingCategoryRenderSettings Settings = GetSettings();

	// Initial color-mode selection.
	TSharedPtr<EObjectTrackingCategoryColorMode> InitialMode = ColorModeOptions[0];
	for (const TSharedPtr<EObjectTrackingCategoryColorMode>& Option : ColorModeOptions)
	{
		if (*Option == Settings.ColorMode)
		{
			InitialMode = Option;
			break;
		}
	}

	// Initial marker-shape selection.
	TSharedPtr<EObjectTrackingMarkerShape> InitialShape = ShapeOptions[0];
	for (const TSharedPtr<EObjectTrackingMarkerShape>& Option : ShapeOptions)
	{
		if (*Option == Settings.MarkerShape)
		{
			InitialShape = Option;
			break;
		}
	}

	// Reference-category options. The edited category itself is allowed: each object then measures the distance to its
	// nearest other object of the same category.
	TSharedPtr<FString> InitialReference;
	Extender->EnumerateCategories([this, &InitialReference, &Settings](const FString& InCategory)
	{
		TSharedPtr<FString> Option = MakeShared<FString>(InCategory);
		ReferenceCategoryOptions.Add(Option);
		if (InCategory.Equals(Settings.DistanceReferenceCategory))
		{
			InitialReference = Option;
		}
	});

	static const FVector4 ColorBlockCornerRadius(4.0f, 4.0f, 4.0f, 4.0f);
	static const FVector2D ColorBlockSize(48.0f, 16.0f);

	ChildSlot
	[
		SNew(SBox)
		.MinDesiredWidth(280.0f)
		.Padding(8.0f)
		[
			SNew(SVerticalBox)

			// Color mode.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				MakeLabeledRow(LOCTEXT("ColorModeLabel", "Color mode"),
					SNew(SComboBox<TSharedPtr<EObjectTrackingCategoryColorMode>>)
					.OptionsSource(&ColorModeOptions)
					.InitiallySelectedItem(InitialMode)
					.OnGenerateWidget(this, &SObjectTrackingCategoryCustomization::OnGenerateColorModeWidget)
					.OnSelectionChanged(this, &SObjectTrackingCategoryCustomization::OnColorModeSelectionChanged)
					[
						SNew(STextBlock).Text(this, &SObjectTrackingCategoryCustomization::GetCurrentColorModeText)
					])
			]

			// Solid color row.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SBox)
				.Visibility(this, &SObjectTrackingCategoryCustomization::GetManualRowVisibility)
				[
					MakeLabeledRow(LOCTEXT("SolidColorLabel", "Color"),
						SNew(SColorBlock)
						.Size(ColorBlockSize)
						.CornerRadius(ColorBlockCornerRadius)
						.Color(this, &SObjectTrackingCategoryCustomization::GetSlotColor, EColorSlot::Solid)
						.OnMouseButtonDown(this, &SObjectTrackingCategoryCustomization::OnColorBlockClicked, EColorSlot::Solid))
				]
			]

			// Distance-mode rows.
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.Visibility(this, &SObjectTrackingCategoryCustomization::GetDistanceRowVisibility)
				[
					SNew(SVerticalBox)

					// Reference category.
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(2.0f)
					[
						MakeLabeledRow(LOCTEXT("ReferenceCategoryLabel", "Distance from"),
							SNew(SComboBox<TSharedPtr<FString>>)
							.OptionsSource(&ReferenceCategoryOptions)
							.InitiallySelectedItem(InitialReference)
							.OnGenerateWidget(this, &SObjectTrackingCategoryCustomization::OnGenerateReferenceCategoryWidget)
							.OnSelectionChanged(this, &SObjectTrackingCategoryCustomization::OnReferenceCategorySelectionChanged)
							[
								SNew(STextBlock).Text(this, &SObjectTrackingCategoryCustomization::GetCurrentReferenceCategoryText)
							])
					]

					// Color Near.
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(2.0f)
					[
						MakeLabeledRow(LOCTEXT("ColorNearLabel", "Color Near"),
							SNew(SColorBlock)
							.Size(ColorBlockSize)
							.CornerRadius(ColorBlockCornerRadius)
							.Color(this, &SObjectTrackingCategoryCustomization::GetSlotColor, EColorSlot::Near)
							.OnMouseButtonDown(this, &SObjectTrackingCategoryCustomization::OnColorBlockClicked, EColorSlot::Near))
					]

					// Color Far.
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(2.0f)
					[
						MakeLabeledRow(LOCTEXT("ColorFarLabel", "Color Far"),
							SNew(SColorBlock)
							.Size(ColorBlockSize)
							.CornerRadius(ColorBlockCornerRadius)
							.Color(this, &SObjectTrackingCategoryCustomization::GetSlotColor, EColorSlot::Far)
							.OnMouseButtonDown(this, &SObjectTrackingCategoryCustomization::OnColorBlockClicked, EColorSlot::Far))
					]

					// Min distance.
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(2.0f)
					[
						MakeLabeledRow(LOCTEXT("MinDistanceLabel", "Min distance (cm)"),
							SNew(SSpinBox<float>)
							// [10m, 1km]: the upper bound caps the per-object nearest-reference search radius.
							.MinValue(1000.0f)
							.MaxValue(100000.0f)
							.MinSliderValue(1000.0f)
							.MaxSliderValue(100000.0f)
							.Value(this, &SObjectTrackingCategoryCustomization::GetFloatSetting, &FObjectTrackingCategoryRenderSettings::DistanceMin)
							.OnValueChanged(this, &SObjectTrackingCategoryCustomization::OnFloatSettingChanged, &FObjectTrackingCategoryRenderSettings::DistanceMin)
							.OnValueCommitted(this, &SObjectTrackingCategoryCustomization::OnFloatSettingCommitted, &FObjectTrackingCategoryRenderSettings::DistanceMin))
					]

					// Max distance.
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(2.0f)
					[
						MakeLabeledRow(LOCTEXT("MaxDistanceLabel", "Max distance (cm)"),
							SNew(SSpinBox<float>)
							// [10m, 1km]: the upper bound caps the per-object nearest-reference search radius.
							.MinValue(1000.0f)
							.MaxValue(100000.0f)
							.MinSliderValue(1000.0f)
							.MaxSliderValue(100000.0f)
							.Value(this, &SObjectTrackingCategoryCustomization::GetFloatSetting, &FObjectTrackingCategoryRenderSettings::DistanceMax)
							.OnValueChanged(this, &SObjectTrackingCategoryCustomization::OnFloatSettingChanged, &FObjectTrackingCategoryRenderSettings::DistanceMax)
							.OnValueCommitted(this, &SObjectTrackingCategoryCustomization::OnFloatSettingCommitted, &FObjectTrackingCategoryRenderSettings::DistanceMax))
					]
				]
			]

			// Separator before the shape section.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 6.0f, 0.0f, 2.0f)
			[
				SNew(STextBlock).Text(LOCTEXT("ShapeHeader", "Marker shape"))
			]

			// Shape type.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				MakeLabeledRow(LOCTEXT("ShapeLabel", "Shape"),
					SNew(SComboBox<TSharedPtr<EObjectTrackingMarkerShape>>)
					.OptionsSource(&ShapeOptions)
					.InitiallySelectedItem(InitialShape)
					.OnGenerateWidget(this, &SObjectTrackingCategoryCustomization::OnGenerateShapeWidget)
					.OnSelectionChanged(this, &SObjectTrackingCategoryCustomization::OnShapeSelectionChanged)
					[
						SNew(STextBlock).Text(this, &SObjectTrackingCategoryCustomization::GetCurrentShapeText)
					])
			]

			// Shape size / radius.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SBox)
				.Visibility(this, &SObjectTrackingCategoryCustomization::GetShapeSizeRowVisibility)
				[
					MakeLabeledRow(TAttribute<FText>(this, &SObjectTrackingCategoryCustomization::GetShapeSizeLabel),
						SNew(SSpinBox<float>)
						.MinValue(0.0f)
						.MaxValue(TNumericLimits<float>::Max())
						.MinSliderValue(0.0f)
						.MaxSliderValue(20000.0f)
						.Value(this, &SObjectTrackingCategoryCustomization::GetFloatSetting, &FObjectTrackingCategoryRenderSettings::ShapeSize)
						.OnValueChanged(this, &SObjectTrackingCategoryCustomization::OnFloatSettingChanged, &FObjectTrackingCategoryRenderSettings::ShapeSize)
						.OnValueCommitted(this, &SObjectTrackingCategoryCustomization::OnFloatSettingCommitted, &FObjectTrackingCategoryRenderSettings::ShapeSize))
				]
			]
		]
	];
}

const FObjectTrackingCategoryRenderSettings& SObjectTrackingCategoryCustomization::GetSettings() const
{
	return Extender->GetCategoryRenderSettings(Category);
}

void SObjectTrackingCategoryCustomization::CommitSettings(const FObjectTrackingCategoryRenderSettings& InSettings)
{
	Extender->SetCategoryRenderSettings(Category, InSettings);
	Extender->SaveCategoryRenderSettings();
}

TSharedRef<SWidget> SObjectTrackingCategoryCustomization::OnGenerateColorModeWidget(TSharedPtr<EObjectTrackingCategoryColorMode> InMode) const
{
	return SNew(STextBlock).Text(UE::ObjectTrackingInsights::Private::ColorModeToText(InMode.IsValid() ? *InMode : EObjectTrackingCategoryColorMode::Auto));
}

void SObjectTrackingCategoryCustomization::OnColorModeSelectionChanged(TSharedPtr<EObjectTrackingCategoryColorMode> InMode, ESelectInfo::Type SelectInfo)
{
	if (!InMode.IsValid() || SelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	FObjectTrackingCategoryRenderSettings Settings = GetSettings();
	Settings.ColorMode = *InMode;
	CommitSettings(Settings);
}

FText SObjectTrackingCategoryCustomization::GetCurrentColorModeText() const
{
	return UE::ObjectTrackingInsights::Private::ColorModeToText(GetSettings().ColorMode);
}

TSharedRef<SWidget> SObjectTrackingCategoryCustomization::OnGenerateReferenceCategoryWidget(TSharedPtr<FString> InCategory) const
{
	return SNew(STextBlock).Text(FText::FromString(InCategory.IsValid() ? *InCategory : FString()));
}

void SObjectTrackingCategoryCustomization::OnReferenceCategorySelectionChanged(TSharedPtr<FString> InCategory, ESelectInfo::Type SelectInfo)
{
	if (!InCategory.IsValid() || SelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	FObjectTrackingCategoryRenderSettings Settings = GetSettings();
	Settings.DistanceReferenceCategory = *InCategory;
	CommitSettings(Settings);
}

FText SObjectTrackingCategoryCustomization::GetCurrentReferenceCategoryText() const
{
	const FString& Reference = GetSettings().DistanceReferenceCategory;
	if (Reference.IsEmpty())
	{
		return LOCTEXT("ReferenceCategoryNone", "(select a category)");
	}
	return FText::FromString(Reference);
}

EVisibility SObjectTrackingCategoryCustomization::GetManualRowVisibility() const
{
	return GetSettings().ColorMode == EObjectTrackingCategoryColorMode::Manual ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SObjectTrackingCategoryCustomization::GetDistanceRowVisibility() const
{
	return GetSettings().ColorMode == EObjectTrackingCategoryColorMode::DistanceFromCategory ? EVisibility::Visible : EVisibility::Collapsed;
}

FLinearColor SObjectTrackingCategoryCustomization::GetSlotColor(EColorSlot InSlot) const
{
	const FObjectTrackingCategoryRenderSettings& Settings = GetSettings();
	switch (InSlot)
	{
	case EColorSlot::Near:
		return Settings.ColorNear;
	case EColorSlot::Far:
		return Settings.ColorFar;
	case EColorSlot::Solid:
	default:
		return Settings.ManualColor;
	}
}

FReply SObjectTrackingCategoryCustomization::OnColorBlockClicked(const FGeometry& InGeometry, const FPointerEvent& InPointerEvent, EColorSlot InSlot)
{
	if (InPointerEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	using namespace UE::ObjectTrackingInsights::Private;

	// The picker is opened as a child menu of this popup, so dismissing the popup also dismisses the picker. The popup
	// widget may already be destroyed by the time the picker's close callback runs though, so the callbacks must not
	// capture 'this'. They capture the extender instead and a copy of the category name.
	FObjectTrackingSpatialPlotViewExtender* const PickerExtender = Extender;
	const FString CategoryName = Category;
	const FLinearColor InitialColor = GetSlotColor(InSlot);

	auto ApplyColor = [PickerExtender, CategoryName, InSlot](FLinearColor NewColor)
	{
		FObjectTrackingCategoryRenderSettings Settings = PickerExtender->GetCategoryRenderSettings(CategoryName);
		switch (InSlot)
		{
		case EColorSlot::Near:
			Settings.ColorNear = NewColor;
			break;
		case EColorSlot::Far:
			Settings.ColorFar = NewColor;
			break;
		case EColorSlot::Solid:
		default:
			Settings.ManualColor = NewColor;
			break;
		}
		// The picker commits continuously while dragging; only update memory here and persist when the window closes.
		PickerExtender->SetCategoryRenderSettings(CategoryName, Settings);
	};

	// The menu is pushed manually rather than through OpenColorPicker(bOpenAsMenu) so the picker can be wrapped in a widget
	// that handles Escape: by default any menu dismisses the whole menu stack on Escape, which would also close this popup.
	// The picker is only added once the menu exists (it needs the menu window), so the menu stack can't keep the window on
	// screen from the content's desired size. Pre-adjust the summon location with a size estimate instead, like OpenColorPicker
	// does: the default picker size plus room for the color theme blocks.
	const FVector2f CursorPos = FSlateApplication::Get().GetCursorPos();
	const FVector2f WindowSizeEstimate = FVector2f(SColorPicker::DEFAULT_WINDOW_SIZE) + FVector2f(0.0f, 130.0f);
	const FVector2f SummonLocation = FSlateApplication::Get().CalculatePopupWindowPosition(
		FSlateRect(CursorPos, CursorPos), WindowSizeEstimate, /*bAutoAdjustForDPIScale*/ true, FVector2f::ZeroVector, Orient_Horizontal);

	TSharedRef<SColorPickerMenuContent> MenuContent = SNew(SColorPickerMenuContent);
	const TSharedPtr<IMenu> Menu = FSlateApplication::Get().PushMenu(
		AsShared(),
		FWidgetPath(),
		MenuContent,
		SummonLocation,
		FPopupTransitionEffect(FPopupTransitionEffect::None),
		/*bFocusImmediately*/ false,
		FVector2f::ZeroVector,
		EPopupMethod::CreateNewWindow,
		/*bIsCollapsedByParent*/ false);
	if (!Menu.IsValid())
	{
		return FReply::Handled();
	}

	// Escape behaves like the Cancel button: restore the initial color and close the picker only.
	TWeakPtr<IMenu> WeakMenu = Menu;
	MenuContent->SetOnEscape(FSimpleDelegate::CreateLambda([ApplyColor, InitialColor, WeakMenu]()
	{
		ApplyColor(InitialColor);
		if (TSharedPtr<IMenu> PinnedMenu = WeakMenu.Pin())
		{
			PinnedMenu->Dismiss();
		}
	}));

	MenuContent->SetContent(
		SNew(SColorPicker)
		.TargetColorAttribute(InitialColor)
		.UseAlpha(false)
		.ParentWindow(Menu->GetOwnedWindow())
		.OnColorCommitted_Lambda(ApplyColor)
		.OnColorPickerWindowClosed_Lambda([PickerExtender](const TSharedRef<SWindow>&)
		{
			PickerExtender->SaveCategoryRenderSettings();
		}));

	// Focus the wrapper so key presses reach it instead of this popup.
	FSlateApplication::Get().SetAllUserFocus(MenuContent, EFocusCause::SetDirectly);
	return FReply::Handled();
}

float SObjectTrackingCategoryCustomization::GetFloatSetting(FFloatSettingMember InMember) const
{
	return GetSettings().*InMember;
}

void SObjectTrackingCategoryCustomization::OnFloatSettingChanged(float InValue, FFloatSettingMember InMember)
{
	FObjectTrackingCategoryRenderSettings Settings = GetSettings();
	Settings.*InMember = FMath::Max(0.0f, InValue);
	Extender->SetCategoryRenderSettings(Category, Settings);
}

void SObjectTrackingCategoryCustomization::OnFloatSettingCommitted(float InValue, ETextCommit::Type InCommitType, FFloatSettingMember InMember)
{
	FObjectTrackingCategoryRenderSettings Settings = GetSettings();
	Settings.*InMember = FMath::Max(0.0f, InValue);
	CommitSettings(Settings);
}

TSharedRef<SWidget> SObjectTrackingCategoryCustomization::OnGenerateShapeWidget(TSharedPtr<EObjectTrackingMarkerShape> InShape) const
{
	return SNew(STextBlock).Text(UE::ObjectTrackingInsights::Private::ShapeToText(InShape.IsValid() ? *InShape : EObjectTrackingMarkerShape::None));
}

void SObjectTrackingCategoryCustomization::OnShapeSelectionChanged(TSharedPtr<EObjectTrackingMarkerShape> InShape, ESelectInfo::Type SelectInfo)
{
	if (!InShape.IsValid() || SelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	FObjectTrackingCategoryRenderSettings Settings = GetSettings();
	Settings.MarkerShape = *InShape;
	CommitSettings(Settings);
}

FText SObjectTrackingCategoryCustomization::GetCurrentShapeText() const
{
	return UE::ObjectTrackingInsights::Private::ShapeToText(GetSettings().MarkerShape);
}

EVisibility SObjectTrackingCategoryCustomization::GetShapeSizeRowVisibility() const
{
	return GetSettings().MarkerShape != EObjectTrackingMarkerShape::None ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SObjectTrackingCategoryCustomization::GetShapeSizeLabel() const
{
	return GetSettings().MarkerShape == EObjectTrackingMarkerShape::Circle
		? LOCTEXT("ShapeRadiusLabel", "Radius (cm)")
		: LOCTEXT("ShapeSizeLabel", "Size (cm)");
}

#undef LOCTEXT_NAMESPACE
