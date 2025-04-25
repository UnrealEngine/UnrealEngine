// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Styling/SlateTypes.h"
#include "Containers/ObservableArray.h"

DECLARE_DELEGATE_OneParam(FOnCheckboxChangedSignature, ECheckBoxState)

class SMultiSelectComboBox : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMultiSelectComboBox) {}
		SLATE_ARGUMENT(TArray<TSharedPtr<FString>>*, SelectValues)
		SLATE_EVENT(FOnCheckboxChangedSignature, OnCheckboxChanged)
	SLATE_END_ARGS()

	virtual ~SMultiSelectComboBox();

	void Construct(const FArguments& InArgs);

private:
	TSharedRef<class SWidget> GenerateMenuItems();

	void OnSelectedChangedFromMultiselect(TSharedPtr<FString> Value);

	FReply OnLabelClick();

	TArray<FString> CheckedValues;
	TArray<TSharedPtr<FString>>* SelectValues;
};