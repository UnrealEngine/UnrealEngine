// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Templates/SharedPointer.h"

class FGaussianSplatEditorViewModel;

class SGaussianSplatEditorDetails : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SGaussianSplatEditorDetails) {}
	SLATE_END_ARGS()
	
public:
	void Construct(FArguments InArgs, TSharedPtr<FGaussianSplatEditorViewModel> ViewModel);
	virtual ~SGaussianSplatEditorDetails() = default;

private:
	FText GetAssetName() const;
	FText GetRawMemoryUsage() const;
	FText GetRuntimeMemoryUsage() const;
	FText GetNumSplats() const;
	FText GetSHDegree() const;
	FText GetBounds() const;

	ECheckBoxState IsUseQuantizedFormat() const;
	void SetUseQuantizedFormat(ECheckBoxState CheckState);

	FReply ResetPreviewRotation();

private:
	TSharedPtr<FGaussianSplatEditorViewModel> ViewModel;
};
