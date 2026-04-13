// Copyright Epic Games, Inc. All Rights Reserved.
#include "AudioInsightsToolbarWidgets.h"

#include "AudioInsightsSettings.h"
#include "AudioInsightsStyle.h"
#include "AudioInsightsTimingViewExtender.h"
#include "Cache/AudioInsightsCacheManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IAudioInsightsModule.h"
#include "Internationalization/Text.h"
#include "Settings/CacheSettings.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	namespace ToolbarWidgetsPrivate
	{
		static const FText CachePauseTooltipText = LOCTEXT("AudioInsightsToolbar_CachePause_TooltipText", "Click to pause monitoring.\n\nDepending on your cache settings, this may also stop the cache collecting data from the current session.");
		static const FText CacheResumeTooltipText = LOCTEXT("AudioInsightsToolbar_CacheResume_TooltipText", "Click to resume monitoring.");

		static const FText CacheStatsTitleText = LOCTEXT("AudioInsightsToolbar_CacheStats_Title", "Cache Size: ");
		static const FText CacheStatsMemoryText = LOCTEXT("AudioInsightsToolbar_CacheStats_Memory", "{0} / {1}");
		static const FText CacheStatsDurationText = LOCTEXT("AudioInsightsToolbar_CacheStats_Duration", " : Duration: ");
		static const FText CacheStatsDurationValueText = LOCTEXT("AudioInsightsToolbar_CacheStats_DurationValue", "{0}s");

		static const FText CacheSettingsHeaderText = LOCTEXT("AudioInsightsToolbar_CacheSettings_HeaderText", "Cache Settings");
		static const FText CacheSettingsShowStatsText = LOCTEXT("AudioInsightsToolbar_CacheSettings_ShowCacheStats", "Show Cache Stats");
		static const FText CacheSettingsShowStatsTooltipText = LOCTEXT("AudioInsightsToolbar_CacheSettings_ShowCacheStatsTooltip", "Shows/Hides Cache Stats");

		static const FText SettingsTooltipText = LOCTEXT("AudioInsightsToolbar_Settings_TooltipText", "Settings");

	} // namespace ToolbarWidgetsPrivate

	FToolbarWidgets::FToolbarWidgets()
	{
		InitializeDelegates();
	}

	FToolbarWidgets::~FToolbarWidgets()
	{
		DeinitializeDelegates();
	}

	void FToolbarWidgets::InitializeDelegates()
	{
		FAudioInsightsTimingViewExtender& TimingViewExtender = IAudioInsightsModule::GetChecked().GetTimingViewExtender();

		OnTimingViewTimeMarkerChangedHandle = TimingViewExtender.OnTimingViewTimeMarkerChanged.AddRaw(this, &FToolbarWidgets::OnTimingViewTimeMarkerChanged);
		OnTimeControlMethodResetHandle = TimingViewExtender.OnTimeControlMethodReset.AddRaw(this, &FToolbarWidgets::OnTimeControlMethodReset);
	}

	void FToolbarWidgets::DeinitializeDelegates()
	{
		FAudioInsightsTimingViewExtender& TimingViewExtender = IAudioInsightsModule::GetChecked().GetTimingViewExtender();

		if (OnTimingViewTimeMarkerChangedHandle.IsValid())
		{
			TimingViewExtender.OnTimingViewTimeMarkerChanged.Remove(OnTimingViewTimeMarkerChangedHandle);
			OnTimingViewTimeMarkerChangedHandle.Reset();
		}

		if (OnTimeControlMethodResetHandle.IsValid())
		{
			TimingViewExtender.OnTimeControlMethodReset.Remove(OnTimeControlMethodResetHandle);
			OnTimeControlMethodResetHandle.Reset();
		}
	}

	void FToolbarWidgets::OnTimingViewTimeMarkerChanged(double InTimeMarker)
	{
		bIsPaused = true;
	}

	void FToolbarWidgets::OnTimeControlMethodReset()
	{
		bIsPaused = false;
	}

	TSharedRef<SWidget> FToolbarWidgets::MakePauseButtonWidget()
	{
		using namespace ToolbarWidgetsPrivate;

		return SNew(SButton)
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
			.ToolTipText_Lambda([this]()
			{
				return bIsPaused ? CacheResumeTooltipText : CachePauseTooltipText;
			})
			.OnClicked_Lambda([this]()
			{
				FAudioInsightsTimingViewExtender& TimingViewExtender = IAudioInsightsModule::GetChecked().GetTimingViewExtender();

				if (bIsPaused)
				{
					TimingViewExtender.ResumeTimeMarker();
				}
				else
				{
					const double PauseTime = IAudioInsightsModule::GetChecked().GetCacheManager().GetCacheEndTimeStamp();
					TimingViewExtender.PauseTimeMarker(PauseTime, ESystemControllingTimeMarker::External);
				}

				return FReply::Handled();
			})
			[
				SNew(SBox)
				.HeightOverride(16.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.VAlign(VAlign_Center)
					.AutoWidth()
					[
						SNew(SImage)
						.Image(FSlateStyle::Get().GetBrush("AudioInsights.Icon.Pause"))
						.ColorAndOpacity_Lambda([this]()
						{
							return bIsPaused ? FStyleColors::AccentBlue : FSlateColor::UseForeground();
						})
					]
				]
			];
	}

	TSharedRef<SWidget> FToolbarWidgets::MakeCacheStatsWidget()
	{
		using namespace ToolbarWidgetsPrivate;

		constexpr FLinearColor CacheStatsColor(1.0f, 1.0f, 1.0f, 0.5f);

		const auto CacheStatsVisibilityLambda = []()
		{
			if (const TObjectPtr<const UAudioInsightsSettings> Settings = GetDefault<UAudioInsightsSettings>())
			{
				const FCacheSettings& CacheSettings = Settings->CacheSettings;
				return CacheSettings.bShowCacheStats ? EVisibility::Visible : EVisibility::Collapsed;
			}

			return EVisibility::Collapsed;
		};

		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.Padding(12.0f, 0.0f, 0.0f, 0.0f)
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Justification(ETextJustify::Center)
				.ColorAndOpacity(CacheStatsColor)
				.Text(CacheStatsTitleText)
				.Visibility_Lambda(CacheStatsVisibilityLambda)
			]

			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Justification(ETextJustify::Center)
				.Text_Lambda([]()
				{
					FAudioInsightsCacheManager& CacheManager = IAudioInsightsModule::GetChecked().GetCacheManager();
					const float CacheSizeMb = static_cast<float>(CacheManager.GetUsedCacheSize()) / 1000000.0f;
					const float MaxCacheSizeMb = static_cast<float>(CacheManager.GetMaxCacheSize()) / 1000000.0f;

					return FText::Format(CacheStatsMemoryText
										, FText::AsNumber(CacheSizeMb, FSlateStyle::Get().GetMemoryFormat())
										, FSlateStyle::Get().FormatMemoryAsMegabytes(MaxCacheSizeMb));
				})
				.Visibility_Lambda(CacheStatsVisibilityLambda)
			]

			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Justification(ETextJustify::Center)
				.ColorAndOpacity(CacheStatsColor)
				.Text(CacheStatsDurationText)
				.Visibility_Lambda(CacheStatsVisibilityLambda)
			]

			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Justification(ETextJustify::Center)
				.Text_Lambda([]()
				{
					FAudioInsightsCacheManager& CacheManager = IAudioInsightsModule::GetChecked().GetCacheManager();
					const float CacheDuration = CacheManager.GetCacheDuration();

					return FText::Format(CacheStatsDurationValueText
										, FText::AsNumber(CacheDuration, FSlateStyle::Get().GetShortTimeFormat()));
				})
				.Visibility_Lambda(CacheStatsVisibilityLambda)
			];
	}

	TSharedRef<SWidget> FToolbarWidgets::MakeSettingsMenuContent()
	{
		using namespace ToolbarWidgetsPrivate;

		FMenuBuilder MenuBuilder(false /*bShouldCloseWindowAfterMenuSelection*/, TSharedPtr<FUICommandList>());

		if (IAudioInsightsModule::IsLiveMonitoringSession())
		{
			MenuBuilder.BeginSection("AudioInsightsToolbarSettingActions", CacheSettingsHeaderText);
			{
				MenuBuilder.AddMenuEntry(
					CacheSettingsShowStatsText,
					CacheSettingsShowStatsTooltipText,
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([]()
						{
							if (TObjectPtr<UAudioInsightsSettings> Settings = GetMutableDefault<UAudioInsightsSettings>())
							{
								FCacheSettings& CacheSettings = Settings->CacheSettings;
								CacheSettings.bShowCacheStats = !CacheSettings.bShowCacheStats;
								Settings->SaveCacheSettings();
							}
						}),
						FCanExecuteAction(),
						FIsActionChecked::CreateLambda([]()
						{
							if (const TObjectPtr<const UAudioInsightsSettings> Settings = GetDefault<UAudioInsightsSettings>())
							{
								const FCacheSettings& CacheSettings = Settings->CacheSettings;
								return CacheSettings.bShowCacheStats;
							}

							return false;
						})
					),
					NAME_None,
					EUserInterfaceActionType::ToggleButton
				);
			}

			MenuBuilder.EndSection();
		}

		return MenuBuilder.MakeWidget();
	}

	TSharedRef<SWidget> FToolbarWidgets::MakeSettingsButtonWidget()
	{
		using namespace ToolbarWidgetsPrivate;

		return SNew(SComboButton)
			.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
			.OnGetMenuContent_Lambda([this]()
			{
				return MakeSettingsMenuContent();
			})
			.MenuPlacement(EMenuPlacement::MenuPlacement_ComboBoxRight)
			.HasDownArrow(false)
			.ToolTipText(SettingsTooltipText)
			.ButtonContent()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(5.0, 0.0f)
				[
					SNew(SImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
					.Image(FSlateStyle::Get().GetBrush("AudioInsights.Icon.Settings"))
					.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
				]
			];
	}
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
