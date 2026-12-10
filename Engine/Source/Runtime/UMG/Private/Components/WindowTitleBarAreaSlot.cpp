// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/WindowTitleBarAreaSlot.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SWindowTitleBarArea.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WindowTitleBarAreaSlot)

/////////////////////////////////////////////////////
// UWindowTitleBarAreaSlot

UWindowTitleBarAreaSlot::UWindowTitleBarAreaSlot(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Padding = FMargin(0.f);

	HorizontalAlignment = HAlign_Fill;
	VerticalAlignment = VAlign_Fill;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UWindowTitleBarAreaSlot::BuildSlot(TSharedRef<SWindowTitleBarArea> InWindowTitleBarArea)
{
	WindowTitleBarArea = InWindowTitleBarArea;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	WindowTitleBarArea->SetPadding(Padding);
	WindowTitleBarArea->SetHAlign(HorizontalAlignment);
	WindowTitleBarArea->SetVAlign(VerticalAlignment);
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	WindowTitleBarArea->SetContent(Content ? Content->TakeWidget() : SNullWidget::NullWidget);
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FMargin UWindowTitleBarAreaSlot::GetPadding() const
{
	return Padding;
}

void UWindowTitleBarAreaSlot::SetPadding(FMargin InPadding)
{
	Padding = InPadding;
	// Parent is null once the slot has been removed from its panel (or before it is added to one).
	if (UWindowTitleBarArea* TitleBarArea = Cast<UWindowTitleBarArea>(Parent))
	{
		TitleBarArea->SetPadding(InPadding);
	}
}

EHorizontalAlignment UWindowTitleBarAreaSlot::GetHorizontalAlignment() const
{
	return HorizontalAlignment;
}

void UWindowTitleBarAreaSlot::SetHorizontalAlignment(EHorizontalAlignment InHorizontalAlignment)
{
	HorizontalAlignment = InHorizontalAlignment;
	// Parent is null once the slot has been removed from its panel (or before it is added to one).
	if (UWindowTitleBarArea* TitleBarArea = Cast<UWindowTitleBarArea>(Parent))
	{
		TitleBarArea->SetHorizontalAlignment(InHorizontalAlignment);
	}
}

EVerticalAlignment UWindowTitleBarAreaSlot::GetVerticalAlignment() const
{
	return VerticalAlignment;
}

void UWindowTitleBarAreaSlot::SetVerticalAlignment(EVerticalAlignment InVerticalAlignment)
{
	VerticalAlignment = InVerticalAlignment;
	// Parent is null once the slot has been removed from its panel (or before it is added to one).
	if (UWindowTitleBarArea* TitleBarArea = Cast<UWindowTitleBarArea>(Parent))
	{
		TitleBarArea->SetVerticalAlignment(InVerticalAlignment);
	}
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void UWindowTitleBarAreaSlot::SynchronizeProperties()
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (WindowTitleBarArea.IsValid())
	{
		SetPadding(Padding);
		SetHorizontalAlignment(HorizontalAlignment);
		SetVerticalAlignment(VerticalAlignment);
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UWindowTitleBarAreaSlot::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);

	WindowTitleBarArea.Reset();
}

