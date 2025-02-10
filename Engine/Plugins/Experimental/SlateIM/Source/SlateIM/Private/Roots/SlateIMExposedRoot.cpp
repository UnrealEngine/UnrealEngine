// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateIMExposedRoot.h"

#include "Misc/SlateIMSlotData.h"
#include "Widgets/Layout/SBox.h"


FSlateIMExposedRoot::FSlateIMExposedRoot()
	: ExposedWidget(SNew(SBox))
{
}

FSlateIMExposedRoot::~FSlateIMExposedRoot()
{
	ExposedWidget->SetContent(SNullWidget::NullWidget);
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
	return ExposedWidget;
}
