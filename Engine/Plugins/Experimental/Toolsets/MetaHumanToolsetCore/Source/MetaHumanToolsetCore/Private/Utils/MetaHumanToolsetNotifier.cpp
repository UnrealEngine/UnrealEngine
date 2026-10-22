// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/MetaHumanToolsetNotifier.h"

TSharedRef<FMetaHumanToolsetNotifier> FMetaHumanToolsetNotifier::Attach(
	const FText& InTitle,
	TOptional<FButtonInfo> InButtonInfo,
	const FFormatConfig& InFormatConfig)
{
	return MakeShared<FMetaHumanToolsetNotifier>(FCaptureProgressNotifier::Attach(InTitle, MoveTemp(InButtonInfo), InFormatConfig), FPrivateToken());
}

FMetaHumanToolsetNotifier::FMetaHumanToolsetNotifier(TSharedRef<FCaptureProgressNotifier> InNotifier, FPrivateToken)
	: Notifier(MoveTemp(InNotifier))
{
}

void FMetaHumanToolsetNotifier::SetTotal(float InTotal)
{
	Notifier->SetTotal(InTotal);
}

void FMetaHumanToolsetNotifier::UpdateProgress(float InCompleted)
{
	Notifier->UpdateProgress(InCompleted);
}

void FMetaHumanToolsetNotifier::SetTitle(const FText& InTitle)
{
	Notifier->SetTitle(InTitle);
}

void FMetaHumanToolsetNotifier::FinishSuccess(const FText& InMessage)
{
	Notifier->FinishSuccess(InMessage);
}

void FMetaHumanToolsetNotifier::FinishFailure(const FText& InMessage)
{
	Notifier->FinishFailure(InMessage);
}
