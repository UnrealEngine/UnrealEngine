// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateIMExposedRoot.h"

#include "Misc/SlateIMSlotData.h"
#include "Widgets/Layout/SBox.h"


FSlateIMExposedRoot::FSlateIMExposedRoot()
{
}

FSlateIMExposedRoot::~FSlateIMExposedRoot()
{
	if (ExposedWidget.IsValid())
	{
		ExposedWidget->SetContent(SNullWidget::NullWidget);
	}
}

void FSlateIMExposedRoot::UpdateRoot(const FStringView& Title, FVector2f Offset, FVector2f Size)
{
	if (!ExposedWidget.IsValid())
	{
		SAssignNew(ExposedWidget, SBox);
	}
}

void FSlateIMExposedRoot::UpdateChild(TSharedRef<SWidget> Child, const FSlateIMSlotData& AlignmentData)
{
	ExposedWidget->SetContent(Child);
	ExposedWidget->SetPadding(AlignmentData.Padding);
	ExposedWidget->SetHAlign(AlignmentData.HorizontalAlignment);
	ExposedWidget->SetVAlign(AlignmentData.VerticalAlignment);
}

TSharedRef<SWidget> FSlateIMExposedRoot::GetExposedWidget() const
{
	return ExposedWidget ? ExposedWidget.ToSharedRef() : SNullWidget::NullWidget;
}
