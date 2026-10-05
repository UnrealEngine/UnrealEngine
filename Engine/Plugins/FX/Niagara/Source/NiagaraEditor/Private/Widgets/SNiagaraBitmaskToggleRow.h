// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

// A segmented row of independent toggle buttons, one per bit starting from bit 0
class SNiagaraBitmaskToggleRow : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_RetVal_OneParam(ECheckBoxState, FOnGetBitState, int32 /*BitIndex*/);
	DECLARE_DELEGATE_TwoParams(FOnBitChanged, int32 /*BitIndex*/, bool /*bIsSet*/);

	struct FBit
	{
		FText Label;
		FText ToolTip;
	};

	SLATE_BEGIN_ARGS(SNiagaraBitmaskToggleRow) {}
		SLATE_ARGUMENT(TArray<FBit>, Bits)
		SLATE_EVENT(FOnGetBitState, OnGetBitState)
		SLATE_EVENT(FOnBitChanged, OnBitChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FOnGetBitState OnGetBitState;
	FOnBitChanged OnBitChanged;
};
