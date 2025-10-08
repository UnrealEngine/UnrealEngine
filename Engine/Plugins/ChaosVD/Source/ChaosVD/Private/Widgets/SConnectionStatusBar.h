// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

namespace Chaos::VD
{

/**
 * Status Bar widget that provides information about active CVD connections
 */
class SConnectionStatusBar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SConnectionStatusBar)
	{
	}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	const FSlateBrush* GetStateBackgroundIcon() const;
	FText GetTitleText() const;
	FText GetTitleToolTipText() const;
	FSlateColor GetDownloadIconColor() const;
	FSlateColor GetUploadingIconColor() const;
	FSlateColor GetWaitingIconColor() const;
	FSlateColor GetReadyIconColor() const;

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	void UpdateConnectionStatus(double DeltaTime);

	double ElapsedTime = 0.0;
	double ElapsedTimeSinceLastUpdate = 0.0;

	enum class EState
	{
		Ready,
		ReceivingData,
		WaitingForData
	};
	EState State = EState::Ready;

	int64 CurrentPendingBytes = 0;
	uint64 CurrentReceivedDataBytesPerSecond = 0;
	uint64 CurrentTotalReceivedData = 0;
};

}
