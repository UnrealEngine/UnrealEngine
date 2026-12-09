// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SLiveLinkRecordingSessionInfo.h"

#include "Layout/WidgetPath.h"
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
			SAssignNew(SessionNameField, SEditableTextBox)
			.MinDesiredWidth(60)
			.Padding(IntraElementPadding)
			.IsEnabled(this, &SLiveLinkRecordingSessionInfo::CanEditSessionInfo)
			.ToolTipText(this, &SLiveLinkRecordingSessionInfo::GetSessionInfoToolTipText)
			.Text_Lambda([&SessionInfo] { return FText::FromString(SessionInfo.GetSessionName()); })
			.OnTextChanged(this, &SLiveLinkRecordingSessionInfo::HandleSessionNameChanged)
			.OnTextCommitted(this, &SLiveLinkRecordingSessionInfo::HandleSessionNameCommitted)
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
			SAssignNew(SlateNameField, SEditableTextBox)
			.Padding(IntraElementPadding)
			.MinDesiredWidth(60)
			.IsEnabled(this, &SLiveLinkRecordingSessionInfo::CanEditSessionInfo)
			.ToolTipText(this, &SLiveLinkRecordingSessionInfo::GetSessionInfoToolTipText)
			.Text_Lambda([&SessionInfo] { return FText::FromString(SessionInfo.GetSlateName()); })
			.OnTextChanged(this, &SLiveLinkRecordingSessionInfo::HandleSlateNameChanged)
			.OnTextCommitted(this, &SLiveLinkRecordingSessionInfo::HandleSlateNameCommitted)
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
			.IsEnabled(this, &SLiveLinkRecordingSessionInfo::CanEditSessionInfo)
			.ToolTipText(this, &SLiveLinkRecordingSessionInfo::GetSessionInfoToolTipText)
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


void SLiveLinkRecordingSessionInfo::OnFocusChanging(const FWeakWidgetPath& InPreviousFocusPath, const FWidgetPath& InNewWidgetPath, const FFocusEvent& InFocusEvent)
{
	if (PendingSessionName.IsSet() && HasFocusLeftField(SessionNameField, InPreviousFocusPath, InNewWidgetPath))
	{
		PushSessionName(PendingSessionName.GetValue());
	}

	if (PendingSlateName.IsSet() && HasFocusLeftField(SlateNameField, InPreviousFocusPath, InNewWidgetPath))
	{
		PushSlateName(PendingSlateName.GetValue());
	}
}


void SLiveLinkRecordingSessionInfo::HandleSessionNameChanged(const FText& InSessionName)
{
	PendingSessionName = InSessionName;
}


void SLiveLinkRecordingSessionInfo::HandleSessionNameCommitted(const FText& InSessionName, ETextCommit::Type InCommitType)
{
	PushSessionName(InSessionName);
}


void SLiveLinkRecordingSessionInfo::HandleSlateNameChanged(const FText& InSlateName)
{
	PendingSlateName = InSlateName;
}


void SLiveLinkRecordingSessionInfo::HandleSlateNameCommitted(const FText& InSlateName, ETextCommit::Type InCommitType)
{
	PushSlateName(InSlateName);
}


void SLiveLinkRecordingSessionInfo::PushSessionName(const FText& InSessionName)
{
	// InSessionName may reference PendingSessionName's value, so read it before resetting.
	const FString SessionName = InSessionName.ToString();
	PendingSessionName.Reset();

	ILiveLinkRecordingSession& SessionInfo = ILiveLinkRecordingSession::Get();

	if (!SessionName.Equals(SessionInfo.GetSessionName(), ESearchCase::CaseSensitive))
	{
		SessionInfo.SetSessionName(SessionName);
	}
}


void SLiveLinkRecordingSessionInfo::PushSlateName(const FText& InSlateName)
{
	// InSlateName may reference PendingSlateName's value, so read it before resetting.
	const FString SlateName = InSlateName.ToString();
	PendingSlateName.Reset();

	ILiveLinkRecordingSession& SessionInfo = ILiveLinkRecordingSession::Get();

	if (!SlateName.Equals(SessionInfo.GetSlateName(), ESearchCase::CaseSensitive))
	{
		SessionInfo.SetSlateName(SlateName);
	}
}


bool SLiveLinkRecordingSessionInfo::CanEditSessionInfo() const
{
	return !ILiveLinkRecordingSession::Get().IsRecording();
}


FText SLiveLinkRecordingSessionInfo::GetSessionInfoToolTipText() const
{
	if (!CanEditSessionInfo())
	{
		return LOCTEXT("SessionInfoLockedToolTip", "Locked while recording.");
	}

	return FText::GetEmpty();
}


bool SLiveLinkRecordingSessionInfo::HasFocusLeftField(const TSharedPtr<SEditableTextBox>& InField, const FWeakWidgetPath& InPreviousFocusPath, const FWidgetPath& InNewWidgetPath)
{
	if (!InField.IsValid())
	{
		return false;
	}

	return InPreviousFocusPath.ContainsWidget(InField.Get()) && !InNewWidgetPath.ContainsWidget(InField.Get());
}


#undef LOCTEXT_NAMESPACE
