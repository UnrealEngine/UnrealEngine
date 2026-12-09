// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioMeterDisplayOptions.h"
#include "Misc/Optional.h"
#include "Types/SlateStructs.h"
#include "Views/DashboardViewFactory.h"

#define UE_API AUDIOINSIGHTS_API

class SHorizontalBox;
class SScrollBox;
class SWidget;
enum class EAudioMeterNameEllipsisMode : uint8;

namespace UE::Audio::Insights
{
	class SAudioMeterView;
	struct FAudioMeterInfo;

	class FAudioMetersPanelDashboardViewFactory : public IDashboardViewFactory, public TSharedFromThis<FAudioMetersPanelDashboardViewFactory>
	{
	public:
		UE_API FAudioMetersPanelDashboardViewFactory();
		UE_API virtual ~FAudioMetersPanelDashboardViewFactory();

		UE_API virtual FName GetName() const override;
		UE_API virtual FText GetDisplayName() const override;
		UE_API virtual EDefaultDashboardTabStack GetDefaultTabStack() const override;
		UE_API virtual FSlateIcon GetIcon() const override;
		UE_API virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;

	private:
		void HandleOnAddAudioMeter(const uint32 InEntryId, const TSharedRef<FAudioMeterInfo>& InAudioMeterInfo, const FText& InName, const FSlateColor& InNameColor, const FName& InAssetName);
		void HandleOnRemoveAudioMeter(const uint32 InEntryId);
		void HandleOnUpdateAudioMeterInfo(const uint32 InEntryId, const TSharedRef<FAudioMeterInfo>& InAudioMeterInfo, const FText& InName);

		void AddAudioMeterView(const TSharedRef<SAudioMeterView>& InAudioMeterView);

		TSharedRef<SWidget> OnGetSettingsMenuContent();
		void HandleOnSettingsMenuOpenChanged(const bool bInIsOpen);

		FAudioMeterDisplayOptions GetMeterDisplayOptions() const;
		void ApplyDisplayOptionsToViews(const FAudioMeterDisplayOptions& InDisplayOptions);
		void PreviewMeterDisplayOptions(const FAudioMeterDisplayOptions& InDisplayOptions);
		void HandleOnMeterDisplayOptionsChanged(const FAudioMeterDisplayOptions& InDisplayOptions);

		EAudioMeterNameEllipsisMode GetNameEllipsisMode() const;
		void HandleOnNameEllipsisModeChanged(const EAudioMeterNameEllipsisMode InNameEllipsisMode);

		int32 GetMetersSpacing() const;
		void ApplyMetersSpacingToViews(const int32 InMetersSpacing);
		void PreviewMetersSpacing(const int32 InMetersSpacing);
		void HandleOnMetersSpacingChanged(const int32 InMetersSpacing);

		bool GetNameWordWrap() const;
		void HandleOnNameWordWrapToggled();

		FOptionalSize GetMaxNameDesiredHeight() const;

		static void SaveAudioMetersPanelDashboardSettings();

		TSharedPtr<SScrollBox> AudioMeterWidgetsScrollBox;
		TSharedPtr<SHorizontalBox> AudioMeterWidgetsContainer;
		TMap<uint32, TSharedRef<SAudioMeterView>> AudioMeterViews;

		// Transient values previewed from the open settings menu; committed values live in the config settings
		TOptional<FAudioMeterDisplayOptions> PreviewedDisplayOptions;
		TOptional<int32> PreviewedMetersSpacing;
	};
} // namespace UE::Audio::Insights

#undef UE_API
