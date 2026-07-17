// Copyright Epic Games, Inc. All Rights Reserved.

#include "KismetPins/SGraphPinIntegerSlider.h"

#include "EdGraph/EdGraphPin.h"
#include "Misc/AssertionMacros.h"
#include "SGraphPin.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class SWidget;

void SGraphPinIntegerSlider::Construct(const FArguments& InArgs, UEdGraphPin* InGraphPinObj, FProperty* InProperty)
{
	SGraphPinNumSlider<int32>::Construct(SGraphPinNumSlider<int32>::FArguments(), InGraphPinObj, InProperty);
}

TSharedRef<SWidget>	SGraphPinIntegerSlider::GetDefaultValueWidget()
{
	check(GraphPinObj);

	return SGraphPinNumSlider<int32>::GetDefaultValueWidget();
}
