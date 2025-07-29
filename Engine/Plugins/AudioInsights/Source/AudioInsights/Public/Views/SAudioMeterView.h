// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

class SAudioMeterWidget;

namespace UE::Audio::Insights
{
	class IAudioMeterableEntry;

	class SAudioMeterView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAudioMeterView)
			: _NameText(FText::GetEmpty())
			, _NameTextColor(FSlateColor(FColor::White))
		{}
			SLATE_ARGUMENT(FText, NameText)
			SLATE_ARGUMENT(FSlateColor, NameTextColor)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedPtr<IAudioMeterableEntry>& InAudioMeterableEntry);

		void SetAudioMeterChannelInfo(const TSharedRef<IAudioMeterableEntry>& InAudioMeterableEntry);

	protected:
		TSharedPtr<SAudioMeterWidget> AudioMeterWidget;
	};
} // namespace UE::Audio::Insights
