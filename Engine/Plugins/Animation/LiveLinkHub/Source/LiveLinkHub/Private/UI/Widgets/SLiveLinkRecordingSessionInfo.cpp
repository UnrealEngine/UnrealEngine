// Copyright Epic Games, Inc. All Rights Reserved.

#include "SLiveLinkRecordingSessionInfo.h"

#include "LiveLinkHub/ILiveLinkRecordingSession.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"


#define LOCTEXT_NAMESPACE "SLiveLinkRecordingSessionInfo"


void SLiveLinkRecordingSessionInfo::Construct(const FArguments& InArgs)
{
	const FMargin IntraElementPadding = FMargin(6.0, 4.0);

	ILiveLinkRecordingSession& SessionInfo = ILiveLinkRecordingSession::Get();

	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(STextBlock)
			.Margin(IntraElementPadding)
			.Text(LOCTEXT("SessionEditLabel", "Session"))
		]
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SEditableTextBox)
			.MinDesiredWidth(60)
			.Padding(IntraElementPadding)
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
			.Margin(IntraElementPadding)
			.Text(LOCTEXT("SlateEditLabel", "Slate"))
		]
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SEditableTextBox)
			.Padding(IntraElementPadding)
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
			.Margin(IntraElementPadding)
			.Text(LOCTEXT("TakeEditLabel", "Take"))
		]
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(SSpinBox<int32>)
			.MinDesiredWidth(20)
			.ContentPadding(FMargin(0.f, 1.5f))
			.MinValue(1)
			.Delta(1)
			.Value_Lambda([&SessionInfo] { return SessionInfo.GetTakeNumber(); })
			.OnValueChanged_Lambda([&SessionInfo]
				(int32 InTakeNumber)
				{
					if (SessionInfo.GetTakeNumber() != InTakeNumber)
					{
						SessionInfo.SetTakeNumber(InTakeNumber);
					}
				})
			.OnValueCommitted_Lambda([&SessionInfo]
				(int32 InTakeNumber, ETextCommit::Type)
				{
					SessionInfo.SetTakeNumber(InTakeNumber);
				})
		]
	];
}


#undef LOCTEXT_NAMESPACE
