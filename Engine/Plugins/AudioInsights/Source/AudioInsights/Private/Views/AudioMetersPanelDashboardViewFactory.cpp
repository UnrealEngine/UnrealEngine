// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Views/AudioMetersPanelDashboardViewFactory.h"

#include "AudioInsightsSettings.h"
#include "AudioInsightsStyle.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Providers/AudioMeterProvider.h"
#include "SAudioMeterWidget.h"
#include "Styling/AppStyle.h"
#include "Views/SAudioMeterView.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	namespace AudioMetersPanelDashboardViewFactoryPrivate
	{
		FAudioMetersPanelDashboardSettings& GetDashboardSettings()
		{
			return GetMutableDefault<UAudioInsightsSettings>()->AudioMetersPanelDashboardSettings;
		}
	}

	FAudioMetersPanelDashboardViewFactory::FAudioMetersPanelDashboardViewFactory()
	{
		FAudioMeterProvider::OnAddAudioMeter.BindRaw(this, &FAudioMetersPanelDashboardViewFactory::HandleOnAddAudioMeter);
		FAudioMeterProvider::OnRemoveAudioMeter.BindRaw(this, &FAudioMetersPanelDashboardViewFactory::HandleOnRemoveAudioMeter);
		FAudioMeterProvider::OnUpdateAudioMeterInfo.BindRaw(this, &FAudioMetersPanelDashboardViewFactory::HandleOnUpdateAudioMeterInfo);
		FAudioMeterProvider::OnUserEnabledAudioMeter.BindRaw(this, &FAudioMetersPanelDashboardViewFactory::DrawAttentionToTab);
	}

	FAudioMetersPanelDashboardViewFactory::~FAudioMetersPanelDashboardViewFactory()
	{
		FAudioMeterProvider::OnAddAudioMeter.Unbind();
		FAudioMeterProvider::OnRemoveAudioMeter.Unbind();
		FAudioMeterProvider::OnUpdateAudioMeterInfo.Unbind();
		FAudioMeterProvider::OnUserEnabledAudioMeter.Unbind();
	}

	FName FAudioMetersPanelDashboardViewFactory::GetName() const
	{
		return "AudioMetersPanel";
	}

	FText FAudioMetersPanelDashboardViewFactory::GetDisplayName() const
	{
		return LOCTEXT("AudioDashboard_AudioMetersPanelTab_DisplayName", "Audio Meters");
	}

	EDefaultDashboardTabStack FAudioMetersPanelDashboardViewFactory::GetDefaultTabStack() const
	{
		return EDefaultDashboardTabStack::AudioMeters;
	}

	FSlateIcon FAudioMetersPanelDashboardViewFactory::GetIcon() const
	{
		return FSlateStyle::Get().CreateIcon("AudioInsights.Icon.MetersVertical");
	}

	void FAudioMetersPanelDashboardViewFactory::AddAudioMeterView(const TSharedRef<SAudioMeterView>& InAudioMeterView)
	{
		if (AudioMeterWidgetsContainer.IsValid())
		{
			const float MetersSpacing = static_cast<float>(GetMetersSpacing());

			AudioMeterWidgetsContainer->AddSlot()
			.AutoWidth()
			.Padding(MetersSpacing, 0.0f, MetersSpacing, 0.0f)
			[
				InAudioMeterView
			];
		}
	}

	TSharedRef<SWidget> FAudioMetersPanelDashboardViewFactory::MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs)
	{
		if (!AudioMeterWidgetsScrollBox.IsValid())
		{
			SAssignNew(AudioMeterWidgetsContainer, SHorizontalBox);

			// Add any AudioMeterView that could have been added in HandleOnAddAudioMeter while the dashboard was not opened
			for (const auto& [EntryId, AudioMeterView] : AudioMeterViews)
			{
				AddAudioMeterView(AudioMeterView);
			}

			SAssignNew(AudioMeterWidgetsScrollBox, SScrollBox)
			.Orientation(Orient_Horizontal)
			+ SScrollBox::Slot()
			[
				AudioMeterWidgetsContainer.ToSharedRef()
			];
		}

		return SNew(SVerticalBox)
			// Settings button
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Right)
			.Padding(0.0f, 2.0f)
			[
				SNew(SComboButton)
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
				.OnGetMenuContent(this, &FAudioMetersPanelDashboardViewFactory::OnGetSettingsMenuContent)
				.OnMenuOpenChanged(this, &FAudioMetersPanelDashboardViewFactory::HandleOnSettingsMenuOpenChanged)
				.MenuPlacement(EMenuPlacement::MenuPlacement_ComboBoxRight)
				.HasDownArrow(false)
				.ToolTipText(LOCTEXT("AudioMetersPanel_Settings_ToolTip", "Audio Meters settings"))
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					// Settings icon
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(5.0f, 0.0f)
					[
						SNew(SImage)
						.ColorAndOpacity(FSlateColor::UseForeground())
						.Image(FSlateStyle::Get().GetBrush("AudioInsights.Icon.Settings"))
					]
				]
			]
			// Meters
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				AudioMeterWidgetsScrollBox.ToSharedRef()
			];
	}

	void FAudioMetersPanelDashboardViewFactory::HandleOnAddAudioMeter(const uint32 InEntryId, const TSharedRef<FAudioMeterInfo>& InAudioMeterInfo, const FText& InName, const FSlateColor& InNameColor, const FName& InAssetName)
	{
		if (AudioMeterViews.Contains(InEntryId))
		{
			return;
		}

		const TSharedRef<SAudioMeterView>& AudioMeterView = AudioMeterViews.Emplace(InEntryId, SNew(SAudioMeterView, InAudioMeterInfo)
			.NameText(InName)
			.NameTextColor(InNameColor)
			.MeterValueColor(InAudioMeterInfo->MeterColor)
			.DisplayOptions(GetMeterDisplayOptions())
			.NameEllipsisMode(GetNameEllipsisMode())
			.bNameWordWrap(GetNameWordWrap())
			.NameMinDesiredHeight(this, &FAudioMetersPanelDashboardViewFactory::GetMaxNameDesiredHeight)
#if WITH_EDITOR && ENABLE_AUDIO_DEBUG
			.AssetName(InAssetName)
#endif
		);

		AddAudioMeterView(AudioMeterView);

		if (AudioMeterWidgetsScrollBox.IsValid())
		{
			AudioMeterWidgetsScrollBox->Invalidate(EInvalidateWidget::Layout);
		}
	}

	void FAudioMetersPanelDashboardViewFactory::HandleOnRemoveAudioMeter(const uint32 InEntryId)
	{
		const TSharedRef<SAudioMeterView>* FoundAudioMeterView = AudioMeterViews.Find(InEntryId);

		if (FoundAudioMeterView == nullptr)
		{
			return;
		}

		if (AudioMeterWidgetsContainer.IsValid())
		{
			AudioMeterWidgetsContainer->RemoveSlot(*FoundAudioMeterView);
		}

		AudioMeterViews.Remove(InEntryId);

		if (AudioMeterWidgetsScrollBox.IsValid())
		{
			AudioMeterWidgetsScrollBox->Invalidate(EInvalidateWidget::Layout);
		}
	}

	void FAudioMetersPanelDashboardViewFactory::HandleOnUpdateAudioMeterInfo(const uint32 InEntryId, const TSharedRef<FAudioMeterInfo>& InAudioMeterInfo, const FText& InName)
	{
		if (TSharedRef<SAudioMeterView>* FoundAudioMeterView = AudioMeterViews.Find(InEntryId))
		{
			(*FoundAudioMeterView)->SetAudioMeterChannelInfo(InAudioMeterInfo);
			(*FoundAudioMeterView)->SetName(InName);

			if (AudioMeterWidgetsScrollBox.IsValid())
			{
				AudioMeterWidgetsScrollBox->Invalidate(EInvalidateWidget::Layout);
			}
		}
	}

	TSharedRef<SWidget> FAudioMetersPanelDashboardViewFactory::OnGetSettingsMenuContent()
	{
		const TAttribute<FAudioMeterDisplayOptions> DisplayOptions = TAttribute<FAudioMeterDisplayOptions>::CreateSP(this, &FAudioMetersPanelDashboardViewFactory::GetMeterDisplayOptions);
		const SAudioMeterWidget::FOnDisplayOptionsChanged OnDisplayOptionsPreviewed = SAudioMeterWidget::FOnDisplayOptionsChanged::CreateSP(this, &FAudioMetersPanelDashboardViewFactory::PreviewMeterDisplayOptions);
		const SAudioMeterWidget::FOnDisplayOptionsChanged OnDisplayOptionsCommitted = SAudioMeterWidget::FOnDisplayOptionsChanged::CreateSP(this, &FAudioMetersPanelDashboardViewFactory::HandleOnMeterDisplayOptionsChanged);

		constexpr bool bShouldCloseWindowAfterMenuSelection = false;
		FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, nullptr);

		MenuBuilder.BeginSection("AudioMetersPanelSettings", LOCTEXT("AudioMetersPanel_Settings_HeaderText", "Settings"));
		{
			// Min dB / Max dB
			SAudioMeterWidget::AddValueRangeDbMenuEntries(MenuBuilder, DisplayOptions, OnDisplayOptionsPreviewed, OnDisplayOptionsCommitted);

			// Meters spacing
			TSharedRef<SWidget> MetersSpacingWidget = SNew(SNumericEntryBox<int32>)
				.MinDesiredValueWidth(100.0f)
				.MinValue(0)
				.MaxValue(50)
				.MinSliderValue(0)
				.MaxSliderValue(50)
				.AllowSpin(true)
				.Value_Lambda([this]() { return GetMetersSpacing(); })
				.OnValueChanged(this, &FAudioMetersPanelDashboardViewFactory::PreviewMetersSpacing)
				.OnValueCommitted_Lambda([this](const int32 InNewValue, ETextCommit::Type) { HandleOnMetersSpacingChanged(InNewValue); });

			MenuBuilder.AddWidget(
				MetersSpacingWidget,
				LOCTEXT("AudioMetersPanel_MetersSpacing", "Meters Spacing"),
				false /*bInNoIndent*/,
				true /*bInSearchable*/,
				LOCTEXT("AudioMetersPanel_MetersSpacing_ToolTip", "Horizontal padding around each meter"));

			// Name ellipsis mode (inert while word wrap is on, since wrapped names no longer overflow)
			MenuBuilder.AddMenuEntry(
				FUIAction(),
				SNew(SHorizontalBox)
				.IsEnabled_Lambda([this]() { return !GetNameWordWrap(); })
				// Label
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Margin(FMargin(0.0f, 4.0f, 5.0f, 0.0f))
					.Text(LOCTEXT("AudioMetersPanel_NameEllipsis", "Ellipsis"))
				]
				// Ellipsis mode control
				+ SHorizontalBox::Slot()
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				.AutoWidth()
				[
					SNew(SSegmentedControl<EAudioMeterNameEllipsisMode>)
					.OnValueChanged(this, &FAudioMetersPanelDashboardViewFactory::HandleOnNameEllipsisModeChanged)
					.Value_Lambda([this]() { return GetNameEllipsisMode(); })
					// Ellipsis at the start
					+ SSegmentedControl<EAudioMeterNameEllipsisMode>::Slot(EAudioMeterNameEllipsisMode::Start)
					.Text(LOCTEXT("AudioMetersPanel_NameEllipsis_Start", "Start"))
					.ToolTip(LOCTEXT("AudioMetersPanel_NameEllipsis_Start_ToolTip", "Ellipsis at the start of the name; the end stays visible."))
					// Ellipsis in the middle
					+ SSegmentedControl<EAudioMeterNameEllipsisMode>::Slot(EAudioMeterNameEllipsisMode::Middle)
					.Text(LOCTEXT("AudioMetersPanel_NameEllipsis_Middle", "Middle"))
					.ToolTip(LOCTEXT("AudioMetersPanel_NameEllipsis_Middle_ToolTip", "Ellipsis in the middle of the name; both ends stay visible."))
					// Ellipsis at the end
					+ SSegmentedControl<EAudioMeterNameEllipsisMode>::Slot(EAudioMeterNameEllipsisMode::End)
					.Text(LOCTEXT("AudioMetersPanel_NameEllipsis_End", "End"))
					.ToolTip(LOCTEXT("AudioMetersPanel_NameEllipsis_End_ToolTip", "Ellipsis at the end of the name; the start stays visible."))
				],
				NAME_None,
				LOCTEXT("AudioMetersPanel_NameEllipsis_ToolTipText", "Which part of the meter name is elided when it does not fit."),
				EUserInterfaceActionType::CollapsedButton
			);

			// Word wrap
			MenuBuilder.AddMenuEntry(
				LOCTEXT("AudioMetersPanel_WordWrap", "Word Wrap"),
				LOCTEXT("AudioMetersPanel_WordWrap_ToolTip", "Wrap long meter names onto multiple lines"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &FAudioMetersPanelDashboardViewFactory::HandleOnNameWordWrapToggled),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(this, &FAudioMetersPanelDashboardViewFactory::GetNameWordWrap)
				),
				NAME_None,
				EUserInterfaceActionType::ToggleButton
			);
		}
		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

	void FAudioMetersPanelDashboardViewFactory::HandleOnSettingsMenuOpenChanged(const bool bInIsOpen)
	{
		if (bInIsOpen)
		{
			return;
		}

		// Drop previewed-but-uncommitted values and restore the committed settings in the meter views
		if (PreviewedDisplayOptions.IsSet())
		{
			PreviewedDisplayOptions.Reset();
			ApplyDisplayOptionsToViews(GetMeterDisplayOptions());
		}

		if (PreviewedMetersSpacing.IsSet())
		{
			PreviewedMetersSpacing.Reset();
			ApplyMetersSpacingToViews(GetMetersSpacing());
		}
	}

	FAudioMeterDisplayOptions FAudioMetersPanelDashboardViewFactory::GetMeterDisplayOptions() const
	{
		using namespace AudioMetersPanelDashboardViewFactoryPrivate;

		return PreviewedDisplayOptions.Get(GetDashboardSettings().MeterDisplayOptions);
	}

	void FAudioMetersPanelDashboardViewFactory::ApplyDisplayOptionsToViews(const FAudioMeterDisplayOptions& InDisplayOptions)
	{
		for (const auto& [EntryId, AudioMeterView] : AudioMeterViews)
		{
			AudioMeterView->SetDisplayOptions(InDisplayOptions);
		}
	}

	void FAudioMetersPanelDashboardViewFactory::PreviewMeterDisplayOptions(const FAudioMeterDisplayOptions& InDisplayOptions)
	{
		PreviewedDisplayOptions = InDisplayOptions;

		ApplyDisplayOptionsToViews(InDisplayOptions);
	}

	void FAudioMetersPanelDashboardViewFactory::HandleOnMeterDisplayOptionsChanged(const FAudioMeterDisplayOptions& InDisplayOptions)
	{
		using namespace AudioMetersPanelDashboardViewFactoryPrivate;

		PreviewedDisplayOptions.Reset();
		GetDashboardSettings().MeterDisplayOptions = InDisplayOptions;

		SaveAudioMetersPanelDashboardSettings();

		ApplyDisplayOptionsToViews(InDisplayOptions);
	}

	EAudioMeterNameEllipsisMode FAudioMetersPanelDashboardViewFactory::GetNameEllipsisMode() const
	{
		using namespace AudioMetersPanelDashboardViewFactoryPrivate;

		return GetDashboardSettings().NameEllipsisMode;
	}

	void FAudioMetersPanelDashboardViewFactory::HandleOnNameEllipsisModeChanged(const EAudioMeterNameEllipsisMode InNameEllipsisMode)
	{
		using namespace AudioMetersPanelDashboardViewFactoryPrivate;

		GetDashboardSettings().NameEllipsisMode = InNameEllipsisMode;

		SaveAudioMetersPanelDashboardSettings();

		for (const auto& [EntryId, AudioMeterView] : AudioMeterViews)
		{
			AudioMeterView->SetNameEllipsisMode(InNameEllipsisMode);
		}
	}

	int32 FAudioMetersPanelDashboardViewFactory::GetMetersSpacing() const
	{
		using namespace AudioMetersPanelDashboardViewFactoryPrivate;

		return PreviewedMetersSpacing.Get(GetDashboardSettings().MetersSpacing);
	}

	void FAudioMetersPanelDashboardViewFactory::ApplyMetersSpacingToViews(const int32 InMetersSpacing)
	{
		if (AudioMeterWidgetsContainer.IsValid())
		{
			const float MetersSpacing = static_cast<float>(InMetersSpacing);
			const FMargin SlotPadding(MetersSpacing, 0.0f, MetersSpacing, 0.0f);

			for (int32 SlotIndex = 0; SlotIndex < AudioMeterWidgetsContainer->NumSlots(); ++SlotIndex)
			{
				AudioMeterWidgetsContainer->GetSlot(SlotIndex).SetPadding(SlotPadding);
			}
		}
	}

	void FAudioMetersPanelDashboardViewFactory::PreviewMetersSpacing(const int32 InMetersSpacing)
	{
		PreviewedMetersSpacing = InMetersSpacing;

		ApplyMetersSpacingToViews(InMetersSpacing);
	}

	void FAudioMetersPanelDashboardViewFactory::HandleOnMetersSpacingChanged(const int32 InMetersSpacing)
	{
		using namespace AudioMetersPanelDashboardViewFactoryPrivate;

		PreviewedMetersSpacing.Reset();
		GetDashboardSettings().MetersSpacing = InMetersSpacing;

		SaveAudioMetersPanelDashboardSettings();

		ApplyMetersSpacingToViews(InMetersSpacing);
	}

	bool FAudioMetersPanelDashboardViewFactory::GetNameWordWrap() const
	{
		using namespace AudioMetersPanelDashboardViewFactoryPrivate;

		return GetDashboardSettings().bNameWordWrap;
	}

	void FAudioMetersPanelDashboardViewFactory::HandleOnNameWordWrapToggled()
	{
		using namespace AudioMetersPanelDashboardViewFactoryPrivate;

		FAudioMetersPanelDashboardSettings& DashboardSettings = GetDashboardSettings();
		DashboardSettings.bNameWordWrap = !DashboardSettings.bNameWordWrap;

		SaveAudioMetersPanelDashboardSettings();

		for (const auto& [EntryId, AudioMeterView] : AudioMeterViews)
		{
			AudioMeterView->SetNameWordWrap(DashboardSettings.bNameWordWrap);
		}
	}

	FOptionalSize FAudioMetersPanelDashboardViewFactory::GetMaxNameDesiredHeight() const
	{
		float MaxNameHeight = 0.0f;

		for (const auto& [EntryId, AudioMeterView] : AudioMeterViews)
		{
			MaxNameHeight = FMath::Max(MaxNameHeight, AudioMeterView->GetNameDesiredHeight());
		}

		return MaxNameHeight > 0.0f ? FOptionalSize(MaxNameHeight) : FOptionalSize();
	}

	void FAudioMetersPanelDashboardViewFactory::SaveAudioMetersPanelDashboardSettings()
	{
		const FProperty* const Property = UAudioInsightsSettings::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UAudioInsightsSettings, AudioMetersPanelDashboardSettings));

		UAudioInsightsSettings* const AudioInsightsSettings = GetMutableDefault<UAudioInsightsSettings>();
		AudioInsightsSettings->UpdateSinglePropertyInConfigFile(Property, UAudioInsightsSettings::GetAudioInsightsConfigFilename());
	}
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
