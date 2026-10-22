// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CaptureProgressNotifier.h"

#define UE_API METAHUMANTOOLSETCORE_API

/**
 * The toast moved to the CaptureUtilsEditor module (CaptureManagerCore plugin) as FCaptureProgressNotifier; use that
 * in new code. This forwarding class keeps the existing toolsets building, linking and forward-declaring the old name
 * unchanged until each is unified, then goes away with MetaHumanToolsetCore.
 */
class FMetaHumanToolsetNotifier : public TSharedFromThis<FMetaHumanToolsetNotifier>
{
private:

	struct FPrivateToken { explicit FPrivateToken() = default; };

public:

	using FButtonInfo = FCaptureProgressNotifier::FButtonInfo;
	using FFormatConfig = FCaptureProgressNotifier::FFormatConfig;

	/** See FCaptureProgressNotifier::Attach. */
	UE_API static TSharedRef<FMetaHumanToolsetNotifier> Attach(
		const FText& InTitle,
		TOptional<FButtonInfo> InButtonInfo = NullOpt,
		const FFormatConfig& InFormatConfig = FFormatConfig());

	UE_API explicit FMetaHumanToolsetNotifier(TSharedRef<FCaptureProgressNotifier> InNotifier, FPrivateToken);

	UE_API void SetTotal(float InTotal);
	UE_API void UpdateProgress(float InCompleted);
	UE_API void SetTitle(const FText& InTitle);
	UE_API void FinishSuccess(const FText& InMessage);
	UE_API void FinishFailure(const FText& InMessage);

private:

	TSharedRef<FCaptureProgressNotifier> Notifier;
};

#undef UE_API
