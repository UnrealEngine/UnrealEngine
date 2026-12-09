// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioDefines.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Settings/AudioMetersPanelDashboardSettings.h"
#include "Types/SlateStructs.h"
#include "Widgets/SCompoundWidget.h"

class SAudioMeterWidget;
class SBox;
class STextBlock;

namespace UE::Audio::Insights
{
	struct FAudioMeterInfo;

	class SAudioMeterView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAudioMeterView)
			: _NameText(FText::GetEmpty())
			, _NameTextColor(FSlateColor(FColor::White))
			, _MeterValueColor(FSlateColor(FLinearColor::Green))
			, _NameEllipsisMode(EAudioMeterNameEllipsisMode::End)
			, _bNameWordWrap(false)
#if WITH_EDITOR && ENABLE_AUDIO_DEBUG
			, _AssetName(NAME_None)
#endif
		{}
			SLATE_ARGUMENT(FText, NameText)
			SLATE_ARGUMENT(FSlateColor, NameTextColor)
			SLATE_ARGUMENT(FSlateColor, MeterValueColor)
			SLATE_ARGUMENT(TOptional<FAudioMeterDisplayOptions>, DisplayOptions)
			SLATE_ARGUMENT(EAudioMeterNameEllipsisMode, NameEllipsisMode)
			SLATE_ARGUMENT(bool, bNameWordWrap)

			// Minimum height of the name label area; hosts bind this to keep it uniform across meters so the bars stay the same height
			SLATE_ATTRIBUTE(FOptionalSize, NameMinDesiredHeight)
#if WITH_EDITOR && ENABLE_AUDIO_DEBUG
			SLATE_ARGUMENT(FName, AssetName)
#endif
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<FAudioMeterInfo>& InAudioMeterInfo);

		void SetAudioMeterChannelInfo(const TSharedRef<FAudioMeterInfo>& InAudioMeterInfo);
		void SetName(const FText& InName);
		void SetDisplayOptions(const FAudioMeterDisplayOptions& InDisplayOptions);
		void SetNameEllipsisMode(const EAudioMeterNameEllipsisMode InNameEllipsisMode);
		void SetNameWordWrap(const bool bInNameWordWrap);

		float GetNameDesiredHeight() const;

	protected:
		void UpdateNameTextBlock();

		TSharedPtr<SAudioMeterWidget> AudioMeterWidget;
		TSharedPtr<SBox> AudioMeterContainer;
		TSharedPtr<SBox> NameBox;
		TSharedPtr<STextBlock> NameTextBlock;
		FText NameText;
		EAudioMeterNameEllipsisMode NameEllipsisMode = EAudioMeterNameEllipsisMode::End;
		bool bNameWordWrap = false;

#if WITH_EDITOR && ENABLE_AUDIO_DEBUG
		FName AssetName;
#endif
	};
} // namespace UE::Audio::Insights
