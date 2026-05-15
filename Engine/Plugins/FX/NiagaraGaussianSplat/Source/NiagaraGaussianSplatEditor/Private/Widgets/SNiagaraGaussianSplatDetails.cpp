// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNiagaraGaussianSplatDetails.h"

#include "ViewModels/NiagaraGaussianSplatViewModel.h"
#include "GaussianSplat.h"

#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SNiagaraGaussianSplatDetails"

void SNiagaraGaussianSplatDetails::Construct(FArguments InArgs, TSharedPtr<FNiagaraGaussianSplatViewModel> InViewModel)
{
	ViewModel = InViewModel;
	TSharedRef<FNiagaraGaussianSplatViewModel> ViewModelRef = ViewModel.ToSharedRef();

	constexpr int32 PaddingSize = 5;

	// Information view
	TSharedRef<SGridPanel> InfoPanel = SNew(SGridPanel);
	{
		InfoPanel->AddSlot(0, 1).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("AssetName", "Asset Name")) ];
		InfoPanel->AddSlot(1, 1).Padding(PaddingSize) [ SNew(STextBlock).Text(this, &SNiagaraGaussianSplatDetails::GetAssetName) ];

		InfoPanel->AddSlot(0, 2).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("RawMemoryUsage", "Raw Memory Usage (MiB)")) ];
		InfoPanel->AddSlot(1, 2).Padding(PaddingSize) [ SNew(STextBlock).Text(this, &SNiagaraGaussianSplatDetails::GetRawMemoryUsage)];

		InfoPanel->AddSlot(0, 3).Padding(PaddingSize)[SNew(STextBlock).Text(LOCTEXT("RuntimeMemoryUsage", "Runtime Memory Usage (MiB)"))];
		InfoPanel->AddSlot(1, 3).Padding(PaddingSize)[SNew(STextBlock).Text(this, &SNiagaraGaussianSplatDetails::GetRuntimeMemoryUsage)];

		InfoPanel->AddSlot(0, 4).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("NumSplats", "Num Splats")) ];
		InfoPanel->AddSlot(1, 4).Padding(PaddingSize) [ SNew(STextBlock).Text(this, &SNiagaraGaussianSplatDetails::GetNumSplats)];

		InfoPanel->AddSlot(0, 5).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("SHDegree", "SH Degree")) ];
		InfoPanel->AddSlot(1, 5).Padding(PaddingSize) [ SNew(STextBlock).Text(this, &SNiagaraGaussianSplatDetails::GetSHDegree)];

		InfoPanel->AddSlot(0, 6).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("Dimensions", "Dimensions"))];
		InfoPanel->AddSlot(1, 6).Padding(PaddingSize) [ SNew(STextBlock).Text(this, &SNiagaraGaussianSplatDetails::GetBounds)];

		InfoPanel->AddSlot(0, 7).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("UseQuantizedFormat", "Use Quantized Format")) ];
		InfoPanel->AddSlot(1, 7).Padding(PaddingSize)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SNiagaraGaussianSplatDetails::IsUseQuantizedFormat)
			.OnCheckStateChanged(this, &SNiagaraGaussianSplatDetails::SetUseQuantizedFormat)
		];
	}

	// Debugging overlay
	TSharedRef<SGridPanel> DebugPanel = SNew(SGridPanel);
	{
		DebugPanel->AddSlot(0, 0).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("DebugEnabled", "Debug Enabled")) ];
		DebugPanel->AddSlot(1, 0).Padding(PaddingSize)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SNiagaraGaussianSplatDetails::IsDebugEnabled)
			.OnCheckStateChanged(this, &SNiagaraGaussianSplatDetails::SetDebugEnabled)
		];

		DebugPanel->AddSlot(0, 1).Padding(PaddingSize)[SNew(STextBlock).Text(LOCTEXT("DebugIndexStart", "Debug Index Start"))];
		DebugPanel->AddSlot(1, 1).Padding(PaddingSize)
		[
			SNew(SSpinBox<int32>)
			.MinValue(0)
			.MaxValue(this, &SNiagaraGaussianSplatDetails::GetDebugMaxIndex)
			.Value(ViewModelRef, &FNiagaraGaussianSplatViewModel::GetDebugIndexStartIndex)
			.OnValueChanged(ViewModelRef, &FNiagaraGaussianSplatViewModel::SetDebugIndexStartIndex)
		];

		DebugPanel->AddSlot(0, 2).Padding(PaddingSize)[SNew(STextBlock).Text(LOCTEXT("DebugIndexEnd", "Debug Index End"))];
		DebugPanel->AddSlot(1, 2).Padding(PaddingSize)
		[
			SNew(SSpinBox<int32>)
			.MinValue(0)
			.MaxValue(this, &SNiagaraGaussianSplatDetails::GetDebugMaxIndex)
			.Value(ViewModelRef, &FNiagaraGaussianSplatViewModel::GetDebugIndexEndIndex)
			.OnValueChanged(ViewModelRef, &FNiagaraGaussianSplatViewModel::SetDebugIndexEndIndex)
		];

		DebugPanel->AddSlot(0, 3).Padding(PaddingSize) [ SNew(STextBlock).Text(LOCTEXT("ShowDebugOnly", "Show Debug Only")) ];
		DebugPanel->AddSlot(1, 3).Padding(PaddingSize)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SNiagaraGaussianSplatDetails::IsShowDebugOnly)
			.OnCheckStateChanged(this, &SNiagaraGaussianSplatDetails::SetShowDebugOnly)
		];

		DebugPanel->AddSlot(0, 4).Padding(PaddingSize)[SNew(STextBlock).Text(LOCTEXT("MaxSHDegree", "Max SH Degree"))];
		DebugPanel->AddSlot(1, 4).Padding(PaddingSize)
		[
			SNew(SSpinBox<int32>)
			.MinValue(0)
			.MaxValue(3)
			.Value(ViewModelRef, &FNiagaraGaussianSplatViewModel::GetMaxSHDegree)
			.OnValueChanged(ViewModelRef, &FNiagaraGaussianSplatViewModel::SetMaxSHDegree)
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
			DebugPanel
		]
	];
}

FText SNiagaraGaussianSplatDetails::GetAssetName() const
{
	return ViewModel->GetAssetName();
}

FText SNiagaraGaussianSplatDetails::GetRawMemoryUsage() const
{
	return FText::AsNumber(double(ViewModel->GetAssetRawMemoryUsage()) / double(1024.0 * 1024.0));
}

FText SNiagaraGaussianSplatDetails::GetRuntimeMemoryUsage() const
{
	return FText::AsNumber(double(ViewModel->GetAssetRuntimeMemoryUsage()) / double(1024.0 * 1024.0));
}

FText SNiagaraGaussianSplatDetails::GetNumSplats() const
{
	return FText::AsNumber(ViewModel->GetNumberOfSplats());
}

FText SNiagaraGaussianSplatDetails::GetSHDegree() const
{
	return FText::AsNumber(ViewModel->GetSHDegree());
}

FText SNiagaraGaussianSplatDetails::GetBounds() const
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

ECheckBoxState SNiagaraGaussianSplatDetails::IsDebugEnabled() const
{
	return ViewModel->IsDebugEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraGaussianSplatDetails::SetDebugEnabled(ECheckBoxState CheckState)
{
	ViewModel->SetDebugEnabled(CheckState == ECheckBoxState::Checked);
}

ECheckBoxState SNiagaraGaussianSplatDetails::IsShowDebugOnly() const
{
	return ViewModel->IsShowDebugOnly() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraGaussianSplatDetails::SetShowDebugOnly(ECheckBoxState CheckState)
{
	ViewModel->SetShowDebugOnly(CheckState == ECheckBoxState::Checked);
}

ECheckBoxState SNiagaraGaussianSplatDetails::IsUseQuantizedFormat() const
{
	return ViewModel->IsUseQuantizedFormat() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraGaussianSplatDetails::SetUseQuantizedFormat(ECheckBoxState CheckState)
{
	ViewModel->SetUseQuantizedFormat(CheckState == ECheckBoxState::Checked);
}

TOptional<int32> SNiagaraGaussianSplatDetails::GetDebugMaxIndex() const
{
	return ViewModel->GetDebugMaxIndex();
}

#undef LOCTEXT_NAMESPACE
