// Copyright Epic Games, Inc. All Rights Reserved.

#include "SGaussianSplatEditorDetails.h"

#include "ViewModels/GaussianSplatEditorViewModel.h"
#include "GaussianSplat.h"

#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SRotatorInputBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SGaussianSplatEditorDetails"

void SGaussianSplatEditorDetails::Construct(FArguments InArgs, TSharedPtr<FGaussianSplatEditorViewModel> InViewModel)
{
	ViewModel = InViewModel;

	constexpr int32 PaddingSize = 5;

	// Information view
	TSharedRef<SGridPanel> InfoPanel = SNew(SGridPanel);
	{
		InfoPanel->AddSlot(0, 1).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("AssetName", "Asset Name")) ];
		InfoPanel->AddSlot(1, 1).Padding(PaddingSize) [ SNew(STextBlock).Text(this, &SGaussianSplatEditorDetails::GetAssetName) ];

		InfoPanel->AddSlot(0, 2).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("RawMemoryUsage", "Raw Memory Usage (MiB)")) ];
		InfoPanel->AddSlot(1, 2).Padding(PaddingSize) [ SNew(STextBlock).Text(this, &SGaussianSplatEditorDetails::GetRawMemoryUsage)];

		InfoPanel->AddSlot(0, 3).Padding(PaddingSize)[SNew(STextBlock).Text(LOCTEXT("RuntimeMemoryUsage", "Runtime Memory Usage (MiB)"))];
		InfoPanel->AddSlot(1, 3).Padding(PaddingSize)[SNew(STextBlock).Text(this, &SGaussianSplatEditorDetails::GetRuntimeMemoryUsage)];

		InfoPanel->AddSlot(0, 4).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("NumSplats", "Num Splats")) ];
		InfoPanel->AddSlot(1, 4).Padding(PaddingSize) [ SNew(STextBlock).Text(this, &SGaussianSplatEditorDetails::GetNumSplats)];

		InfoPanel->AddSlot(0, 5).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("SHDegree", "SH Degree")) ];
		InfoPanel->AddSlot(1, 5).Padding(PaddingSize) [ SNew(STextBlock).Text(this, &SGaussianSplatEditorDetails::GetSHDegree)];

		InfoPanel->AddSlot(0, 6).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("Dimensions", "Dimensions"))];
		InfoPanel->AddSlot(1, 6).Padding(PaddingSize) [ SNew(STextBlock).Text(this, &SGaussianSplatEditorDetails::GetBounds)];

		InfoPanel->AddSlot(0, 7).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("UseQuantizedFormat", "Use Quantized Format")) ];
		InfoPanel->AddSlot(1, 7).Padding(PaddingSize)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SGaussianSplatEditorDetails::IsUseQuantizedFormat)
			.OnCheckStateChanged(this, &SGaussianSplatEditorDetails::SetUseQuantizedFormat)
		];
	}

	// Preview-only rotation, not saved to the asset
	TSharedRef<SGridPanel> RotationPanel = SNew(SGridPanel).FillColumn(1, 1.0f);
	{
		RotationPanel->AddSlot(0, 0).Padding(PaddingSize).VAlign(VAlign_Center) [ SNew(STextBlock).Text(LOCTEXT("PreviewRotation", "Preview Rotation")) ];
		RotationPanel->AddSlot(1, 0).Padding(PaddingSize)
		[
			SNew(SNumericRotatorInputBox<FRotator::FReal>)
			.bColorAxisLabels(true)
			.AllowSpin(true)
			.Roll_Lambda([this]() { return TOptional<FRotator::FReal>(ViewModel->GetPreviewRotation().Roll); })
			.Pitch_Lambda([this]() { return TOptional<FRotator::FReal>(ViewModel->GetPreviewRotation().Pitch); })
			.Yaw_Lambda([this]() { return TOptional<FRotator::FReal>(ViewModel->GetPreviewRotation().Yaw); })
			.OnRollChanged_Lambda([this](FRotator::FReal Value) { FRotator Rotation = ViewModel->GetPreviewRotation(); Rotation.Roll = Value; ViewModel->SetPreviewRotation(Rotation); })
			.OnPitchChanged_Lambda([this](FRotator::FReal Value) { FRotator Rotation = ViewModel->GetPreviewRotation(); Rotation.Pitch = Value; ViewModel->SetPreviewRotation(Rotation); })
			.OnYawChanged_Lambda([this](FRotator::FReal Value) { FRotator Rotation = ViewModel->GetPreviewRotation(); Rotation.Yaw = Value; ViewModel->SetPreviewRotation(Rotation); })
			.OnRollCommitted_Lambda([this](FRotator::FReal Value, ETextCommit::Type) { FRotator Rotation = ViewModel->GetPreviewRotation(); Rotation.Roll = Value; ViewModel->SetPreviewRotation(Rotation); })
			.OnPitchCommitted_Lambda([this](FRotator::FReal Value, ETextCommit::Type) { FRotator Rotation = ViewModel->GetPreviewRotation(); Rotation.Pitch = Value; ViewModel->SetPreviewRotation(Rotation); })
			.OnYawCommitted_Lambda([this](FRotator::FReal Value, ETextCommit::Type) { FRotator Rotation = ViewModel->GetPreviewRotation(); Rotation.Yaw = Value; ViewModel->SetPreviewRotation(Rotation); })
		];

		RotationPanel->AddSlot(1, 1).Padding(PaddingSize).HAlign(HAlign_Left)
		[
			SNew(SButton)
			.Text(LOCTEXT("ResetPreviewRotation", "Reset Rotation"))
			.ToolTipText(LOCTEXT("ResetPreviewRotationTooltip", "The preview rotation only affects this viewer and is not saved to the asset."))
			.OnClicked(this, &SGaussianSplatEditorDetails::ResetPreviewRotation)
		];
	}

	// Build details
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 10)
		[
			InfoPanel
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 5, 0, 5)
		[
			SNew(SSeparator)
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 10)
		[
			RotationPanel
		]
	];
}

FText SGaussianSplatEditorDetails::GetAssetName() const
{
	return ViewModel->GetAssetName();
}

FText SGaussianSplatEditorDetails::GetRawMemoryUsage() const
{
	return FText::AsNumber(double(ViewModel->GetAssetRawMemoryUsage()) / double(1024.0 * 1024.0));
}

FText SGaussianSplatEditorDetails::GetRuntimeMemoryUsage() const
{
	return FText::AsNumber(double(ViewModel->GetAssetRuntimeMemoryUsage()) / double(1024.0 * 1024.0));
}

FText SGaussianSplatEditorDetails::GetNumSplats() const
{
	return FText::AsNumber(ViewModel->GetNumberOfSplats());
}

FText SGaussianSplatEditorDetails::GetSHDegree() const
{
	return FText::AsNumber(ViewModel->GetSHDegree());
}

FText SGaussianSplatEditorDetails::GetBounds() const
{
	FBox3f Bounds = ViewModel->GetBounds();
	if (Bounds.IsValid)
	{
		const FVector3f Size = Bounds.GetSize();
		return FText::Format(LOCTEXT("DimensionsFormat", "{0} x {1} x {2}"), FMath::CeilToInt(Size.X), FMath::CeilToInt(Size.Y), FMath::CeilToInt(Size.Z));
	}
	else
	{
		return LOCTEXT("InvalidDimensions", "Invalid Dimensions");
	}
}

ECheckBoxState SGaussianSplatEditorDetails::IsUseQuantizedFormat() const
{
	return ViewModel->IsUseQuantizedFormat() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SGaussianSplatEditorDetails::SetUseQuantizedFormat(ECheckBoxState CheckState)
{
	ViewModel->SetUseQuantizedFormat(CheckState == ECheckBoxState::Checked);
}

FReply SGaussianSplatEditorDetails::ResetPreviewRotation()
{
	ViewModel->ResetPreviewRotation();
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
