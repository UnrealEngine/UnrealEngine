// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

#define UE_API AUDIOINSIGHTS_API

class SWidget;

namespace UE::Audio::Insights
{
	class UE_API FToolbarWidgets final
	{
	public:
		FToolbarWidgets();
		~FToolbarWidgets();

		TSharedRef<SWidget> MakePauseButtonWidget();
		TSharedRef<SWidget> MakeCacheStatsWidget();
		TSharedRef<SWidget> MakeSettingsButtonWidget();

	private:
		void InitializeDelegates();
		void DeinitializeDelegates();

		TSharedRef<SWidget> MakeSettingsMenuContent();

		void OnTimingViewTimeMarkerChanged(double InTimeMarker);
		void OnTimeControlMethodReset();

		bool bIsPaused = false;

		FDelegateHandle OnTimingViewTimeMarkerChangedHandle;
		FDelegateHandle OnTimeControlMethodResetHandle;
	};
} // namespace UE::Audio::Insights

#undef UE_API
