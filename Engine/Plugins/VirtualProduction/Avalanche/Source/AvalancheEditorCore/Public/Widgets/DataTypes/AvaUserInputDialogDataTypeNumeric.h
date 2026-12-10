// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/Arithmetic.h"
#include "Widgets/DataTypes/AvaUserInputDialogDataTypeBase.h"
#include "Misc/Optional.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"

template<UE::CArithmetic InNumericType>
	requires (!std::is_same_v<bool, InNumericType>)
struct FAvaUserInputDialogNumericData : public FAvaUserInputDialogDataTypeBase
{
	using FNumericType = InNumericType;
	using ThisStruct = FAvaUserInputDialogNumericData<FNumericType>;

	struct FParams
	{
		FNumericType InitialValue = 0;
		TOptional<FNumericType> InMinValue = TOptional<FNumericType>();
		TOptional<FNumericType> InMaxValue = TOptional<FNumericType>();
	};

	FAvaUserInputDialogNumericData(const FParams& InParams)
		: Value(InParams.InitialValue)
		, MinValue(InParams.MinValue)
		, MaxValue(InParams.MaxValue)
	{
	}

	FNumericType GetValue() const { return Value; }

	//~ Begin FAvaUserInputDialogDataTypeBase
	virtual TSharedRef<SWidget> CreateInputWidget()
	{
		return SNew(SBox)
			.WidthOverride(200.f)
			.HAlign(HAlign_Fill)
			[
				SNew(SSpinBox<FNumericType>)
				.Value(Value)
				.MinValue(MinValue)
				.MaxSliderValue(MinValue)
				.MaxValue(MaxValue)
				.MaxSliderValue(MaxValue)
				.EnableSlider(true)
				.OnValueChanged(this, &ThisStruct::OnValueChanged)
				.OnValueCommitted(this, &ThisStruct::OnValueCommitted)
			];
	}
	//~ End FAvaUserInputDialogDataTypeBase

protected:
	FNumericType Value;
	TOptional<FNumericType> MinValue;
	TOptional<FNumericType> MaxValue;

	void OnValueChanged(FNumericType InValue)
	{
		Value = InValue;
	}

	void OnValueCommitted(FNumericType InValue, ETextCommit::Type InCommitType)
	{
		Value = InValue;
	}
};