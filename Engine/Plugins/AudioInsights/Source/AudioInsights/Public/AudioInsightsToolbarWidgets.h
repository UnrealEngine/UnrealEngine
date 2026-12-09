// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Ticker.h"
#include "Delegates/Delegate.h"
#include "Math/Range.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#define UE_API AUDIOINSIGHTS_API

class SWidget;

namespace UE::Audio::Insights
{
	class FToolbarWidgets final
	{
	public:
		UE_API FToolbarWidgets();
		UE_API ~FToolbarWidgets();

		UE_API TSharedRef<SWidget> MakeCacheLabelWidget();
		UE_API TSharedRef<SWidget> MakeCachePauseButtonWidget();
		UE_API TSharedRef<SWidget> MakeCacheStopButtonWidget();
		UE_API TSharedRef<SWidget> MakeCacheResumeButtonWidget();
		UE_API TSharedRef<SWidget> MakeCacheFollowButtonWidget();
		UE_API TSharedRef<SWidget> MakeCacheCurrentTimestampWidget();
		UE_API TSharedRef<SWidget> MakeCacheBeginTimestampWidget();
		UE_API TSharedRef<SWidget> MakeCacheEndTimestampWidget();
		UE_API TSharedRef<SWidget> MakeCacheSizeAndDurationWidget();
		UE_API TSharedRef<SWidget> MakeCacheNudgeBackButtonWidget();
		UE_API TSharedRef<SWidget> MakeCacheTimelineRulerWidget();
		UE_API TSharedRef<SWidget> MakeCacheNudgeForwardButtonWidget();
		UE_API TSharedRef<SWidget> MakeCacheSettingsButtonWidget();

	private:
		UE_API void InitializeDelegates();
		UE_API void DeinitializeDelegates();

		UE_API TSharedRef<SWidget> MakeCacheSettingsMenuContent();

		UE_API double GetCurrentRelativeTime() const;
		UE_API void OnAnalysisStarting(const double Timestamp);
		UE_API void OnTimingViewTimeMarkerChanged(double InTimeMarker);
		UE_API void OnTimeControlMethodReset();

		void NudgeBack();
		void NudgeForward();
		void StartNudgeRepeat(FTSTicker::FDelegateHandle& OutHandle, TFunction<void()> NudgeFunc);
		void StopNudgeRepeat(FTSTicker::FDelegateHandle& InOutHandle);

		bool bIsPaused = false;
		bool bTimelineAutoScroll = true;
		bool bTimelineViewRangeSetByUser = false;
		bool bIsNudgeBackPressed = false;
		bool bIsNudgeForwardPressed = false;
		double BeginTimestamp = 0.0;
		double PausedTimeMarker = 0.0;
		TRange<double> TimelineViewRange = TRange<double>(0.0, 10.0);

		FDelegateHandle OnAnalysisStartingHandle;
		FDelegateHandle OnTimingViewTimeMarkerChangedHandle;
		FDelegateHandle OnTimeControlMethodResetHandle;
		FTSTicker::FDelegateHandle NudgeBackRepeatHandle;
		FTSTicker::FDelegateHandle NudgeForwardRepeatHandle;
	};
} // namespace UE::Audio::Insights

#undef UE_API
