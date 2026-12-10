// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SConstrainedBox.h"

#include "HAL/PlatformCrt.h"
#include "Layout/Children.h"
#include "Math/UnrealMathUtility.h"
#include "Widgets/SWidget.h"

SLATE_IMPLEMENT_WIDGET(SConstrainedBox)
void SConstrainedBox::PrivateRegisterAttributes(FSlateAttributeInitializer& AttributeInitializer)
{
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "MinWidth", MinWidth, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "MaxWidth", MaxWidth, EInvalidateWidgetReason::Layout);
}

SConstrainedBox::SConstrainedBox()
	: MinWidth(*this)
	, MaxWidth(*this)
{
}

void SConstrainedBox::Construct(const FArguments& InArgs)
{
	MinWidth.Assign(*this, InArgs._MinWidth);
	MaxWidth.Assign(*this, InArgs._MaxWidth);

	ChildSlot
	[
		InArgs._Content.Widget
	];
}

FVector2D SConstrainedBox::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	const float MinWidthVal = MinWidth.Get().Get(0.0f);
	const float MaxWidthVal = MaxWidth.Get().Get(0.0f);

	if (MinWidthVal == 0.0f && MaxWidthVal == 0.0f)
	{
		return SCompoundWidget::ComputeDesiredSize(LayoutScaleMultiplier);
	}
	else
	{
		FVector2f ChildSize = ChildSlot.GetWidget()->GetDesiredSize();

		double XVal = FMath::Max(MinWidthVal, ChildSize.X);
		if (MaxWidthVal > MinWidthVal)
		{
			XVal = FMath::Min(MaxWidthVal, XVal);
		}

		return FVector2D(XVal, ChildSize.Y);
	}
}
