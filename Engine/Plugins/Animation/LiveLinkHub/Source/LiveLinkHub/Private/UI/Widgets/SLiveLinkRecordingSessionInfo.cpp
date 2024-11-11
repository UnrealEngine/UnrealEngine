// Copyright Epic Games, Inc. All Rights Reserved.

#include "SLiveLinkRecordingSessionInfo.h"

#include "ILiveLinkRecordingSessionInfo.h"
#include "SPositiveActionButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"


#define LOCTEXT_NAMESPACE "SLiveLinkRecordingSessionInfo"


void SLiveLinkRecordingSessionInfo::Construct(const FArguments& InArgs)
{
	const double IntraElementPadding = 6.0;

	ILiveLinkRecordingSessionInfo& SessionInfo = ILiveLinkRecordingSessionInfo::Get();

	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(STextBlock)
			.Margin(FMargin(IntraElementPadding, 0.0))
			.Text(LOCTEXT("SessionEditLabel", "Session"))
		]
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SEditableTextBox)
			.MinDesiredWidth(60)
			.Text_Lambda([&SessionInfo] { return FText::FromString(SessionInfo.GetSessionName()); })
			.OnTextCommitted_Lambda([&SessionInfo]
				(const FText& InText, ETextCommit::Type)
				{
					SessionInfo.SetSessionName(InText.ToString());
				})
		]
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(STextBlock)
			.Margin(FMargin(IntraElementPadding, 0.0))
			.Text(LOCTEXT("SlateEditLabel", "Slate"))
		]
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SEditableTextBox)
			.MinDesiredWidth(60)
			.Text_Lambda([&SessionInfo] { return FText::FromString(SessionInfo.GetSlateName()); })
			.OnTextCommitted_Lambda([&SessionInfo]
				(const FText& InText, ETextCommit::Type)
				{
					SessionInfo.SetSlateName(InText.ToString());
				})
		]
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(STextBlock)
			.Margin(FMargin(IntraElementPadding, 0.0))
			.Text(LOCTEXT("TakeEditLabel", "Take"))
		]
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SEditableTextBox)
			.MinDesiredWidth(20)
			.Text_Lambda([&SessionInfo] { return FText::FromString(LexToString(SessionInfo.GetTakeNumber())); })
			.OnTextCommitted_Lambda(
				[&SessionInfo]
				(const FText& InText, ETextCommit::Type)
				{
					int32 TakeNumber;
					LexFromString(TakeNumber, *InText.ToString());
					SessionInfo.SetTakeNumber(TakeNumber);
				})
		]
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		.Padding(IntraElementPadding, 0.0)
		[
			SNew(SPositiveActionButton)
			.Icon(FAppStyle::Get().GetBrush("Icons.Plus"))
			.ToolTipText(LOCTEXT("IncrementTake_ToolTip", "Increment the current take number"))
			.OnClicked_Lambda(
				[&SessionInfo]
				() -> FReply
				{
					SessionInfo.SetTakeNumber(SessionInfo.GetTakeNumber() + 1);
					return FReply::Handled();
				})
		]
	];
}


#undef LOCTEXT_NAMESPACE
