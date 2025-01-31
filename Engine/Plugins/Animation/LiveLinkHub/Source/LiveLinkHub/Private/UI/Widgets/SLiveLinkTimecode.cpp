// Copyright Epic Games, Inc. All Rights Reserved.

#include "SLiveLinkTimecode.h"

#include "UObject/NameTypes.h"

#include "EditorFontGlyphs.h"
#include "Features/IModularFeatures.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Internationalization/Text.h"
#include "Misc/App.h"
#include "UI/Widgets/SLiveLinkTimecode.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/STimecode.h"

#include "Clients/LiveLinkHubProvider.h"
#include "LiveLinkClient.h"
#include "LiveLinkHub.h"
#include "LiveLinkHubCommands.h"
#include "LiveLinkHubMessages.h"
#include "LiveLinkHubModule.h"
#include "Session/LiveLinkHubSessionManager.h"

#define LOCTEXT_NAMESPACE "LiveLinkHub"

namespace UE::LiveLinkTimecode::Private
{
	static FName EnableTimecodeSourceId = TEXT("EnableTimeCodeSource");

	/** We only support a preset list of timecode values + named subjects. */
	static FName System23976fps = TEXT("SystemTime23976fps");
	static FName System24fps = TEXT("SystemTime24fps");
	static FName System25fps = TEXT("SystemTime25fps");
	static FName System2997fps = TEXT("SystemTime2997fps");
	static FName System30fps = TEXT("SystemTime30fps");
	static FName System48fps = TEXT("SystemTime48fps");
	static FName System50fps = TEXT("SystemTime50fps");
	static FName System5994fps = TEXT("SystemTime5994fps");
	static FName System60fps = TEXT("SystemTime60fps");

	struct FTimecodeMenuItem
	{
		FFrameRate Rate;
		FText Label;
		FText ToolTip;
	};
	static const TMap<FName, FTimecodeMenuItem> StaticTimecodeMenu = []()
	{
		TMap<FName, FTimecodeMenuItem> Definition = {
			{System23976fps, {
				FFrameRate(24000,1001),
				LOCTEXT("LiveLinkHubTimecodeSource23976fps", "System Time (23.976 ND fps)"),
				LOCTEXT("LiveLinkHubTimecodeSource23976fps_Tooltip", "Use a 23.976 Non-drop FPS time code based on system time.")
			}},
			{System24fps, {
				FFrameRate(24,1),
				LOCTEXT("LiveLinkHubTimecodeSource24fps", "System Time (24 fps)"),
				LOCTEXT("LiveLinkHubTimecodeSource24fps_Tooltip", "Use a 24 FPS time code based on system time.")
			}},
			{System25fps, {
				FFrameRate(25,1),
				LOCTEXT("LiveLinkHubTimecodeSource25fps", "System Time (25 fps)"),
				LOCTEXT("LiveLinkHubTimecodeSource25fps_Tooltip", "Use a 25 FPS time code based on system time.")
			}},
			{System2997fps, {
				FFrameRate(30000,1001),
				LOCTEXT("LiveLinkHubTimecodeSource2997fps", "System Time (29.97 ND fps)"),
				LOCTEXT("LiveLinkHubTimecodeSource29976fps_Tooltip", "Use a 29.97 Non-drop FPS time code based on system time.")
			}},
			{System30fps, {
				FFrameRate(30,1),
				LOCTEXT("LiveLinkHubTimecodeSource30fps", "System Time (30 fps)"),
				LOCTEXT("LiveLinkHubTimecodeSource30fps_Tooltip", "Use a 30 FPS time code based on system time.")
			}},
			{System48fps, {
				FFrameRate(48,1),
				LOCTEXT("LiveLinkHubTimecodeSource48fps", "System Time (48 fps)"),
				LOCTEXT("LiveLinkHubTimecodeSource48fps_Tooltip", "Use a 48 FPS time code based on system time.")
			}},
			{System50fps, {
				FFrameRate(50,1),
				LOCTEXT("LiveLinkHubTimecodeSource50fps", "System Time (50 fps)"),
				LOCTEXT("LiveLinkHubTimecodeSource50fps_Tooltip", "Use a 50 FPS time code based on system time.")
			}},
			{System5994fps, {
				FFrameRate(60000, 1001),
				LOCTEXT("LiveLinkHubTimecodeSource5994fps", "System Time (59.94 ND fps)"),
				LOCTEXT("LiveLinkHubTimecodeSource5994fps_Tooltip", "Use a 59.94 Non-drp FPS time code based on system time.")
			}},
			{System60fps, {
				FFrameRate(60, 1),
				LOCTEXT("LiveLinkHubTimecodeSource60fps", "System Time (60 fps)"),
				LOCTEXT("LiveLinkHubTimecodeSource60fps_Tooltip", "Use a 60 FPS time code based on system time.")
			}}
		};
		return Definition;
	}();

	/** We only support a preset list of timecode values + named subjects. */
	static FName CustomTimeStep23976fps = TEXT("CustomTimeStepSystemTime23976fps");
	static FName CustomTimeStep24fps = TEXT("CustomTimeStepSystemTime24fps");
	static FName CustomTimeStep25fps = TEXT("CustomTimeStepSystemTime25fps");
	static FName CustomTimeStep2997fps  = TEXT("CustomTimeStepSystemTime2997fps");
	static FName CustomTimeStep30fps    = TEXT("CustomTimeStepSystemTime30fps");
	static FName CustomTimeStep48fps = TEXT("CustomTimeStepSystemTime48fps");
	static FName CustomTimeStep50fps = TEXT("CustomTimeStepSystemTime50fps");
	static FName CustomTimeStep5994fps = TEXT("CustomTimeStepSystemTime5994fps");
	static FName CustomTimeStep60fps = TEXT("CustomTimeStepSystemTime60fps");
	static FName CustomTimeStep100fps = TEXT("CustomTimeStepSystemTime100fps");
	static FName CustomTimeStep120fps = TEXT("CustomTimeStepSystemTime120fps");
	static FName CustomTimeStepUseTimecodeProvider = TEXT("CustomTimeStepUseTimecodeProvider");

	static const TMap<FName, FTimecodeMenuItem> StaticCustomTimeStepMenu = []()
	{
		TMap<FName, FTimecodeMenuItem> Definition = {
			{ CustomTimeStep23976fps,
             { FFrameRate(24000, 1001),
				LOCTEXT("LiveLinkHubCustomTimeStep23976fps", "23.976 ND fps"),
				LOCTEXT("LiveLinkHubCustomTimeStep23976fps_Tooltip", "Use a 23.976 Non-drop FPS timecode for CustomTimeStep.") } },
			{ CustomTimeStep24fps,
             { FFrameRate(24, 1),
				LOCTEXT("LiveLinkHubCustomTimeStep24fps", "24 fps"),
				LOCTEXT("LiveLinkHubCustomTimeStep24fps_Tooltip", "Use a 24 FPS timecode for CustomTimeStep.") }                 },
			{ CustomTimeStep25fps,
             { FFrameRate(25, 1),
				LOCTEXT("LiveLinkHubCustomTimeStep25fps", "25 fps"),
				LOCTEXT("LiveLinkHubCustomTimeStep25fps_Tooltip", "Use a 25 FPS timecode for CustomTimeStep.") }                 },
			{ CustomTimeStep2997fps,
             { FFrameRate(30000, 1001),
				LOCTEXT("LiveLinkHubCustomTimeStep2997fps", "29.97 ND fps"),
				LOCTEXT("LiveLinkHubCustomTimeStep29976fps_Tooltip", "Use a 29.97 Non-drop FPS timecode for CustomTimeStep.") }  },
			{ CustomTimeStep30fps,
             { FFrameRate(30, 1),
				LOCTEXT("LiveLinkHubCustomTimeStep30fps", "30 fps"),
				LOCTEXT("LiveLinkHubCustomTimeStep30fps_Tooltip", "Use a 30 FPS timecode for CustomTimeStep.") }                 },
			{ CustomTimeStep48fps,
             { FFrameRate(48, 1),
				LOCTEXT("LiveLinkHubCustomTimeStep48fps", "48 fps"),
				LOCTEXT("LiveLinkHubCustomTimeStep48fps_Tooltip", "Use a 48 FPS timecode for CustomTimeStep.") }                 },
			{ CustomTimeStep50fps,
             { FFrameRate(50, 1),
				LOCTEXT("LiveLinkHubCustomTimeStep50fps", "50 fps"),
				LOCTEXT("LiveLinkHubCustomTimeStep50fps_Tooltip", "Use a 50 FPS timecode for CustomTimeStep.") }                 },
			{ CustomTimeStep5994fps,
             { FFrameRate(60000, 1001),
				LOCTEXT("LiveLinkHubCustomTimeStep5994fps", "59.94 ND fps"),
				LOCTEXT("LiveLinkHubCustomTimeStep5994fps_Tooltip", "Use a 59.94 Non-drp FPS timecode for CustomTimeStep.") }    },
			{ CustomTimeStep60fps,
             { FFrameRate(60, 1),
				LOCTEXT("LiveLinkHubCustomTimeStep60fps", "60 fps"),
				LOCTEXT("LiveLinkHubCustomTimeStep60fps_Tooltip", "Use a 60 FPS timecode for CustomTimeStep.") }                 },
			{ CustomTimeStep100fps,
             { FFrameRate(100, 1),
				LOCTEXT("LiveLinkHubCustomTimeStep100fps", "100 fps"),
				LOCTEXT("LiveLinkHubCustomTimeStep100fps_Tooltip", "Use a 100 FPS timecode for CustomTimeStep.") }               },
			{
             CustomTimeStep120fps,    { FFrameRate(120, 1),
				  LOCTEXT("LiveLinkHubCustomTimeStep120fps", "120 fps"),
				  LOCTEXT("LiveLinkHubCustomTimeStep120fps_Tooltip", "Use a 120 FPS timecode for CustomTimeStep.") }
		}};
		return Definition;
	}();

}

FSlateColor SLiveLinkTimecode::GetStatusColor() const
{
	if (bCachedIsCustomTimeStepEnabled)
	{
		if (ActiveSubjectCustomTimeStep.IsNone() || ActiveCustomTimeStep.IsNone())
		{
			return FSlateColor(FColor::Red);
		}
	}

	if (!bCachedIsTimecodeSource)
	{
		return FSlateColor(FColor::Yellow);
	}

	return FSlateColor(FColor::Green);
}

FText SLiveLinkTimecode::GetTimecodeTooltip() const
{
	if (bCachedIsCustomTimeStepEnabled)
	{
		if (ActiveSubjectCustomTimeStep.IsNone() || ActiveCustomTimeStep.IsNone())
		{
			return LOCTEXT("LiveLinkTimeCode_CustomTimeStepError", "Connected clients will not be synchronized unless you select both a framerate and a subject for the Custom Time Step.");
		}
	}

	if (bCachedIsTimecodeSource && !bCachedIsCustomTimeStepEnabled)
	{
		return LOCTEXT("LiveLinkTimeCode_TimecodeConnected", "Sending Timecode data to connected editors.");
	}
	else if (!bCachedIsTimecodeSource && bCachedIsCustomTimeStepEnabled)
	{
		return LOCTEXT("LiveLinkTimeCode_CustomTimeStepConnected", "Sending CustomTimestep data to connected editors.");
	}
	else if (bCachedIsTimecodeSource && bCachedIsCustomTimeStepEnabled)
	{
		return LOCTEXT("LiveLinkTimeCode_TimecodeAndCustomTimeStepConnected", "Sending Timecode and CustomTimeStep data to connected editors.");
	}

	return LOCTEXT("LiveLinkTimeCode_NotConnected", "No Timecode or CustomTimeStep data shared with connected editors.");
}

void SLiveLinkTimecode::OnEnableTimecodeToggled()
{
	bCachedIsTimecodeSource = !bCachedIsTimecodeSource;

	if (TSharedPtr<ILiveLinkHubSessionManager> SessionManager = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetSessionManager())
	{
		SessionManager->GetCurrentSession()->SetUseLiveLinkHubAsTimecodeSource(bCachedIsTimecodeSource);
	}

	if (bCachedIsTimecodeSource)
	{
		SendUpdatedTimecodeToEditor(MakeTimecodeSettings());
	}
	else
	{
		// If we're disabling LLH as 
		const TSharedPtr<FLiveLinkHub> LiveLinkHub = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub();
		if (LiveLinkHub.IsValid())
		{
			if (TSharedPtr<FLiveLinkHubProvider> Provider = LiveLinkHub->GetLiveLinkProvider())
			{
				Provider->ResetTimecodeSettings();
			}
		}
	}
}

void SLiveLinkTimecode::OnEnableCustomTimeStepToggled()
{
	bCachedIsCustomTimeStepEnabled = !bCachedIsCustomTimeStepEnabled;

	if (TSharedPtr<ILiveLinkHubSessionManager> SessionManager = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetSessionManager())
	{
		SessionManager->GetCurrentSession()->SetShouldUseLiveLinkHubAsCustomTimeStepSource(bCachedIsCustomTimeStepEnabled);
	}

	if (bCachedIsCustomTimeStepEnabled)
	{
		SendUpdatedCustomTimeStepToEditor(MakeCustomTimeStepSettings());
	}
	else
	{
		// If we're disabling LLH as a CustomTimeStep source, reset the custom time step on the engine.
		const TSharedPtr<FLiveLinkHub> LiveLinkHub = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub();
		if (LiveLinkHub.IsValid())
		{
			if (TSharedPtr<FLiveLinkHubProvider> Provider = LiveLinkHub->GetLiveLinkProvider())
			{
				Provider->ResetCustomTimeStepSettings();
			}
		}
	}
}

void SLiveLinkTimecode::SendUpdatedCustomTimeStepToEditor(const FLiveLinkHubCustomTimeStepSettings& CustomTimeStepSettings)
{
	const TSharedPtr<FLiveLinkHub> LiveLinkHub = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub();
	if (LiveLinkHub.IsValid())
	{
		if (TSharedPtr<FLiveLinkHubProvider> Provider = LiveLinkHub->GetLiveLinkProvider())
		{
			Provider->UpdateCustomTimeStepSettings(CustomTimeStepSettings);
		}
	}
}

FLiveLinkHubTimecodeSettings SLiveLinkTimecode::MakeTimecodeSettings() const
{
	FLiveLinkHubTimecodeSettings Settings;
	using namespace UE::LiveLinkTimecode::Private;

	auto GetSystemTimeSource = [this]() -> TOptional<FLiveLinkHubTimecodeSettings>
		{
			for (const TPair<FName, FTimecodeMenuItem>& Source : StaticTimecodeMenu)
			{
				if (ActiveTimecodeSource == Source.Key)
				{
					FLiveLinkHubTimecodeSettings Settings;
					Settings.Source = ELiveLinkHubTimecodeSource::SystemTimeEditor;
					Settings.DesiredFrameRate = Source.Value.Rate;
					return Settings;
				}
			}
			return {};
		};

	if (TOptional<FLiveLinkHubTimecodeSettings> SystemTimeSource = GetSystemTimeSource())
	{
		Settings = MoveTemp(*SystemTimeSource);
	}
	else
	{
		Settings.Source = ELiveLinkHubTimecodeSource::UseSubjectName;
	}

	Settings.SubjectName = ActiveTimecodeSource;

	return Settings;
}

FLiveLinkHubCustomTimeStepSettings SLiveLinkTimecode::MakeCustomTimeStepSettings() const
{
	FLiveLinkHubCustomTimeStepSettings Settings;
	Settings.SubjectName = ActiveSubjectCustomTimeStep;

	using namespace UE::LiveLinkTimecode::Private;
	for (const TPair<FName, FTimecodeMenuItem>& Source : StaticCustomTimeStepMenu)
	{
		if (ActiveCustomTimeStep == Source.Key)
		{
			Settings.CustomTimeStepRate = Source.Value.Rate;
			break;
		}
	};

	Settings.FrameRateDivider = CachedFrameRateDivider;
	Settings.bLockStepMode = bCachedLockStepMode;

	return Settings;
}

void SLiveLinkTimecode::SendUpdatedTimecodeToEditor(const FLiveLinkHubTimecodeSettings& TimecodeSettings)
{
	const TSharedPtr<FLiveLinkHub> LiveLinkHub = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub();	
	if (LiveLinkHub.IsValid())
	{
		if (TSharedPtr<FLiveLinkHubProvider> Provider = LiveLinkHub->GetLiveLinkProvider())
		{
			Provider->UpdateTimecodeSettings(TimecodeSettings);
		}
	}
}

void SLiveLinkTimecode::UpdateTimecodeSettingsFromSession(const TSharedRef<ILiveLinkHubSession>& InSession)
{
	using namespace UE::LiveLinkTimecode::Private;

	const FLiveLinkHubTimecodeSettings Settings = InSession->GetTimecodeSettings();
	bCachedIsTimecodeSource = InSession->ShouldUseLiveLinkHubAsTimecodeSource();

	ActiveTimecodeSource = Settings.SubjectName.IsNone() ? System24fps : Settings.SubjectName;
}

void SLiveLinkTimecode::UpdateCustomTimeStepSettingsFromSession(const TSharedRef<ILiveLinkHubSession>& InSession)
{
	using namespace UE::LiveLinkTimecode::Private;

	const FLiveLinkHubCustomTimeStepSettings Settings = InSession->GetCustomTimeStepSettings();
	bCachedIsCustomTimeStepEnabled = InSession->ShouldUseLiveLinkHubAsCustomTimeStepSource();
	bCachedLockStepMode = Settings.bLockStepMode;

	const TPair<FName, FTimecodeMenuItem>* TargetItem = Algo::FindByPredicate(StaticCustomTimeStepMenu, [Rate = Settings.CustomTimeStepRate](const TPair<FName, FTimecodeMenuItem>& Source) { return Rate == Source.Value.Rate;  });
	if (TargetItem)
	{
		ActiveCustomTimeStep = TargetItem->Key;
	}

	CachedFrameRateDivider = Settings.FrameRateDivider;
	ActiveSubjectCustomTimeStep = Settings.SubjectName;
}

void SLiveLinkTimecode::SetCustomTimeStepSubject(const FName SubjectName)
{
	if (SubjectName == ActiveSubjectCustomTimeStep)
	{
		ActiveSubjectCustomTimeStep = NAME_None;
	}
	else
	{
		ActiveSubjectCustomTimeStep = SubjectName;
	}

	const FLiveLinkHubCustomTimeStepSettings Settings = MakeCustomTimeStepSettings();

	const TSharedPtr<FLiveLinkHub> LiveLinkHub = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub();
	if (LiveLinkHub.IsValid())
	{
		LiveLinkHub->GetSessionManager()->GetCurrentSession()->SetCustomTimeStepSettings(Settings);
	}

	if (bCachedIsCustomTimeStepEnabled)
	{
		SendUpdatedCustomTimeStepToEditor(Settings);
	}
}

void SLiveLinkTimecode::SetCustomTimeStepRateDivider(uint32 RateDivider)
{
	CachedFrameRateDivider = RateDivider;

	const FLiveLinkHubCustomTimeStepSettings Settings = MakeCustomTimeStepSettings();
	
	const TSharedPtr<FLiveLinkHub> LiveLinkHub = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub();
	if (LiveLinkHub.IsValid())
	{
		LiveLinkHub->GetSessionManager()->GetCurrentSession()->SetCustomTimeStepSettings(Settings);
	}

	if (bCachedIsCustomTimeStepEnabled)
	{
		SendUpdatedCustomTimeStepToEditor(Settings);
	}
}

void SLiveLinkTimecode::SetCustomTimeStep(const FName SourceId)
{
	if (SourceId == ActiveCustomTimeStep)
	{
		return;
	}

	ActiveCustomTimeStep = SourceId;

	const FLiveLinkHubCustomTimeStepSettings Settings = MakeCustomTimeStepSettings();

	const TSharedPtr<FLiveLinkHub> LiveLinkHub = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub();
	if (LiveLinkHub.IsValid())
	{
		LiveLinkHub->GetSessionManager()->GetCurrentSession()->SetCustomTimeStepSettings(Settings);
	}

	if (bCachedIsCustomTimeStepEnabled)
	{
		SendUpdatedCustomTimeStepToEditor(Settings);
	}
}

void SLiveLinkTimecode::SetTimecodeSource(const FName SourceId)
{
	if (SourceId == ActiveTimecodeSource)
	{
		return;
	}

	ActiveTimecodeSource = SourceId;
	
	const FLiveLinkHubTimecodeSettings Settings = MakeTimecodeSettings();
	Settings.AssignTimecodeSettingsAsProviderToEngine();

	const TSharedPtr<FLiveLinkHub> LiveLinkHub = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub();
	if (LiveLinkHub.IsValid())
	{
		LiveLinkHub->GetSessionManager()->GetCurrentSession()->SetTimecodeSettings(Settings);
	}

	if (bCachedIsTimecodeSource)
	{
		SendUpdatedTimecodeToEditor(Settings);
	}
}

TSharedRef<SWidget> SLiveLinkTimecode::MakeFrameRateDivider()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, nullptr);

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		[
			SNew(SSpacer)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, 15.f, 0.f)
		[
			SNew(SBox)
				.WidthOverride(50.f)
				[
					SNew(SNumericEntryBox<uint32>)
						.AllowSpin(true)
						.MinDesiredValueWidth(10)
						.MinValue(1)
						.MinSliderValue(1)
						.MaxSliderValue(100)
						.OnValueChanged_Lambda([this](uint32 NewValue)
						{
							SetCustomTimeStepRateDivider(NewValue);
						})
						.OnEndSliderMovement_Lambda([this](uint32 NewValue)
						{
							CachedFrameRateDivider = NewValue;
						})
					.Value_Lambda([this]()
						{
							return CachedFrameRateDivider;
						})
				]
		];
}

void SLiveLinkTimecode::MakeTimecodeMenuItems(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.BeginSection("LiveLinkHub.Timecode.TimecodeProvider", LOCTEXT("TimecodeProviderSection", "Timecode Provider"));

	auto GenerateUIAction = [this](const FName Id) -> FUIAction
		{
			// Generate a UI Action
			return FUIAction(
				FExecuteAction::CreateSP(this, &SLiveLinkTimecode::SetTimecodeSource, Id),
				FCanExecuteAction::CreateLambda([] { return true; }),
				FIsActionChecked::CreateLambda([this, Id] { return Id == ActiveTimecodeSource; }));
		};
	using namespace UE::LiveLinkTimecode::Private;
	for (const TPair<FName, FTimecodeMenuItem>& Source : StaticTimecodeMenu)
	{
		MenuBuilder.AddMenuEntry(
			Source.Value.Label,
			Source.Value.ToolTip,
			FSlateIcon(),
			GenerateUIAction(Source.Key),
			NAME_None,
			EUserInterfaceActionType::Check);
	}

	constexpr bool bIncludeDisabledSubject = false;
    constexpr bool bIncludeVirtualSubject = true;
	TArray<FLiveLinkSubjectKey> Subjects = WorkingClient->GetSubjects(bIncludeDisabledSubject, bIncludeVirtualSubject);


	for (const FLiveLinkSubjectKey& Subject : Subjects)
	{
		FTextBuilder SubjectText;
		SubjectText.AppendLineFormat(LOCTEXT("LiveLinkHubTimecodeSourceSubject_Tooltip", "{0}'s timecode"), FText::FromName(Subject.SubjectName));
		MenuBuilder.AddMenuEntry(
			FText::FromName(Subject.SubjectName),
			SubjectText.ToText(),
			FSlateIcon(),
			GenerateUIAction(Subject.SubjectName),
			NAME_None,
			EUserInterfaceActionType::Check);
	}
	MenuBuilder.EndSection();
}


void SLiveLinkTimecode::MakeCustomTimeStepMenuItems(FMenuBuilder& MenuBuilder)
{
	auto GenerateUIAction = [this](const FName Id) -> FUIAction
		{
			// Generate a UI Action
			return FUIAction(
				FExecuteAction::CreateSP(this, &SLiveLinkTimecode::SetCustomTimeStep, Id),
				FCanExecuteAction::CreateLambda([] { return true; }),
				FIsActionChecked::CreateLambda([this, Id] { return Id == ActiveCustomTimeStep; }));
		};
	using namespace UE::LiveLinkTimecode::Private;
	for (const TPair<FName, FTimecodeMenuItem>& Source : StaticCustomTimeStepMenu)
	{
		MenuBuilder.AddMenuEntry(
			Source.Value.Label,
			Source.Value.ToolTip,
			FSlateIcon(),
			GenerateUIAction(Source.Key),
			NAME_None,
			EUserInterfaceActionType::Check);
	}

	MenuBuilder.AddMenuSeparator();

	MenuBuilder.AddMenuEntry(
		LOCTEXT("LiveLinkCustomTimeStepStep", "Lock Step Mode"),
		LOCTEXT("LiveLinkCustomTimeStepUseTimecode_Tooltip", "Enable / disable lock step mode."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateLambda(
			[this]() mutable
			{
				bCachedLockStepMode = !bCachedLockStepMode;
			}),
			FCanExecuteAction::CreateLambda([] { return true; }),
			FIsActionChecked::CreateLambda([this] { return bCachedLockStepMode; })),
		NAME_None,
		EUserInterfaceActionType::Check);

	MenuBuilder.AddWidget(MakeFrameRateDivider(), LOCTEXT("FrameRateDivider", "Rate Divider"), false);

	FNewMenuDelegate SubMenuDelegate = FNewMenuDelegate::CreateLambda(
		[this](FMenuBuilder& SubMenuBuilder)
		{
			constexpr bool bIncludeDisabledSubject = false;
			constexpr bool bIncludeVirtualSubject = true;

			TArray<FLiveLinkSubjectKey> Subjects = WorkingClient->GetSubjects(bIncludeDisabledSubject, bIncludeVirtualSubject);

			for (const FLiveLinkSubjectKey& Subject : Subjects)
			{
				FTextBuilder SubjectText;
				SubjectText.AppendLineFormat(
					LOCTEXT("LiveLinkHubCustomTimeStepSourceSubject_Tooltip", "Use {0} as a frame lock source."),
					FText::FromName(Subject.SubjectName)
				);

				FUIAction Action = FUIAction(
					FExecuteAction::CreateSP(this, &SLiveLinkTimecode::SetCustomTimeStepSubject, Subject.SubjectName.Name),
					FCanExecuteAction::CreateLambda([] { return true; }),
					FIsActionChecked::CreateLambda([this, Subject] { return Subject.SubjectName == ActiveSubjectCustomTimeStep; }));

				SubMenuBuilder.AddMenuEntry(
					FText::FromName(Subject.SubjectName),
					SubjectText.ToText(),
					FSlateIcon(),
					Action,
					NAME_None,
					EUserInterfaceActionType::Check);
			}
		});

	MenuBuilder.AddSubMenu(
		LOCTEXT("LiveLinkHubCustomTimeStepSubjectKey", "Subject Key"),
		LOCTEXT("LiveLinkHubTimestepSubjectKey_Tooltip", "The subject that's used for synchronizing the engine."),
		SubMenuDelegate,
		FUIAction(),
		NAME_None,
		EUserInterfaceActionType::None);
}

void SLiveLinkTimecode::OnLockStepModeToggled()
{
	bCachedLockStepMode = !bCachedLockStepMode;

	const FLiveLinkHubCustomTimeStepSettings Settings = MakeCustomTimeStepSettings();

	const TSharedPtr<FLiveLinkHub> LiveLinkHub = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub();
	if (LiveLinkHub.IsValid())
	{
		LiveLinkHub->GetSessionManager()->GetCurrentSession()->SetCustomTimeStepSettings(Settings);
	}

	if (bCachedIsCustomTimeStepEnabled)
	{
		SendUpdatedCustomTimeStepToEditor(Settings);
	}
}

TSharedRef<SWidget> SLiveLinkTimecode::MakeMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, nullptr);

	FNewMenuDelegate TimecodeSubMenuDelegate = FNewMenuDelegate::CreateLambda(
		[this](FMenuBuilder& SubMenuBuilder)
		{
			MakeTimecodeMenuItems(SubMenuBuilder);
		});

	MenuBuilder.AddSubMenu(
		LOCTEXT("LiveLinkHubTimecodeSource", "Enable Timecode Source"),
		LOCTEXT("LiveLinkHubTimecodeSource_Tooltip", "Make this Live Link Hub a time code source for connected editors."),
		TimecodeSubMenuDelegate,
		FUIAction(
			FExecuteAction::CreateSP(this, &SLiveLinkTimecode::OnEnableTimecodeToggled),
			FCanExecuteAction::CreateLambda([] { return true; }),
			FIsActionChecked::CreateLambda([this] { return bCachedIsTimecodeSource; })),
		NAME_None,
		EUserInterfaceActionType::ToggleButton);


	FNewMenuDelegate SubMenuDelegate = FNewMenuDelegate::CreateLambda(
		[this](FMenuBuilder& SubMenuBuilder)
		{
			MakeCustomTimeStepMenuItems(SubMenuBuilder);
		});

	MenuBuilder.AddSubMenu(
		LOCTEXT("LiveLinkHubCustomTimeStep", "Enable Custom Time Step"),
		LOCTEXT("LiveLinkHubTimestep_Tooltip", "Enable CustomTimeStep forces the framerate of connected clients to the choosen value.."),
		SubMenuDelegate,
		FUIAction(
			FExecuteAction::CreateSP(this, &SLiveLinkTimecode::OnEnableCustomTimeStepToggled),
			FCanExecuteAction::CreateLambda([] { return true; }),
			FIsActionChecked::CreateLambda([this] { return bCachedIsCustomTimeStepEnabled; })),
		NAME_None,
		EUserInterfaceActionType::ToggleButton);

	return MenuBuilder.MakeWidget();
}

void SLiveLinkTimecode::Construct(const FArguments& InArgs)
{
	WorkingClient = (FLiveLinkClient*)&IModularFeatures::Get().GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName);
	
	const FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");
	TSharedPtr<ILiveLinkHubSessionManager> SessionManager = LiveLinkHubModule.GetSessionManager();
	if (SessionManager.IsValid())
	{
		UpdateTimecodeSettingsFromSession(SessionManager->GetCurrentSession().ToSharedRef());
		UpdateCustomTimeStepSettingsFromSession(SessionManager->GetCurrentSession().ToSharedRef());

		SessionManager->OnActiveSessionChanged().AddLambda([this](const TSharedRef<ILiveLinkHubSession>& InSession)
		{
			// Update the UI when a config is loaded.
			UpdateTimecodeSettingsFromSession(InSession);
			UpdateCustomTimeStepSettingsFromSession(InSession);
		});
	}

	check(WorkingClient);
	ChildSlot
	[
		SNew(SComboButton)
		.ContentPadding(FMargin(4.0f, 0.0f))
		.MenuPlacement(MenuPlacement_AboveAnchor)
		.OnGetMenuContent(this, &SLiveLinkTimecode::MakeMenu)
		.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
		.HasDownArrow(true)
		.ToolTipText(this, &SLiveLinkTimecode::GetTimecodeTooltip)
		.ButtonContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0, 0, 3, 0)
			[
				SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("FontAwesome.8"))
					.ColorAndOpacity(this, &SLiveLinkTimecode::GetStatusColor)
					.Text(FEditorFontGlyphs::Circle)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2, 0, 5, 0)
			[
				SNew(STimecode)
				.DisplayLabel(false)
				.TimecodeFont(FCoreStyle::Get().GetFontStyle(TEXT("NormalText")))
				.Timecode(MakeAttributeLambda([]
				{
					return FApp::GetTimecode();
				}))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2, 0, 5, 0)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::Get().GetFontStyle(TEXT("NormalText")))
				.Text(MakeAttributeLambda([] {return FApp::GetTimecodeFrameRate().ToPrettyText();}))
			]
    	]
	];
}

#undef LOCTEXT_NAMESPACE
