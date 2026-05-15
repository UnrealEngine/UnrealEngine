// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Templates/SharedPointer.h"

class FNiagaraGaussianSplatViewModel;

class SNiagaraGaussianSplatDetails : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SNiagaraGaussianSplatDetails) {}
	SLATE_END_ARGS()
	
public:
	void Construct(FArguments InArgs, TSharedPtr<FNiagaraGaussianSplatViewModel> ViewModel);
	virtual ~SNiagaraGaussianSplatDetails() = default;

private:
	FText GetAssetName() const;
	FText GetRawMemoryUsage() const;
	FText GetRuntimeMemoryUsage() const;
	FText GetNumSplats() const;
	FText GetSHDegree() const;
	FText GetBounds() const;

	ECheckBoxState IsDebugEnabled() const;
	void SetDebugEnabled(ECheckBoxState CheckState);

	ECheckBoxState IsShowDebugOnly() const;
	void SetShowDebugOnly(ECheckBoxState CheckState);

	ECheckBoxState IsUseQuantizedFormat() const;
	void SetUseQuantizedFormat(ECheckBoxState CheckState);

	TOptional<int32> GetDebugMaxIndex() const;

private:
	TSharedPtr<FNiagaraGaussianSplatViewModel> ViewModel;
};
