// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoviePipelineQuickRenderMenu.h"

#include "Customizations/Graph/MovieGraphQuickRenderSettingsCustomization.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Graph/MovieGraphQuickRender.h"
#include "Misc/MessageDialog.h"
#include "MoviePipelineUtils.h"
#include "MovieRenderPipelineCoreModule.h"
#include "MovieRenderPipelineEditorModule.h"
#include "MovieRenderPipelineEditorUtils.h"
#include "MovieRenderPipelineSettings.h"
#include "MovieRenderPipelineStyle.h"
#include "PropertyEditorModule.h"
#include "SActionButton.h"
#include "Styling/ToolBarStyle.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/SRichTextBlock.h"

class UMovieGraphVariable;
class UMovieGraphConfig;

#define LOCTEXT_NAMESPACE "FMoviePipelineQuickRenderMenu"

void FMoviePipelineQuickRenderMenu::AddQuickRenderButtonToToolMenu(UToolMenu* InMenu)
{
	if (!InMenu)
	{
		return;
	}
	
	FToolMenuSection& Section = InMenu->AddSection(QuickRenderToolbarId);
	Section.AddSeparator("QuickRenderSeparator");
	
	const FToolMenuEntry QuickRenderLaunchButton =
		FToolMenuEntry::InitToolBarButton(
			"QuickRenderToolbarButton",
			FUIAction(
				FExecuteAction::CreateStatic(&FMoviePipelineQuickRenderMenu::QuickRenderButtonPressed)),
			TAttribute<FText>(),
			TAttribute<FText>::Create(
				TAttribute<FText>::FGetter::CreateLambda([]()
				{
					return LOCTEXT("BeginQuickRender", "Begin Quick Render\n\nQuick Render performs a render without having to manually configure a queue and a graph. A typical quick render uses the current map and level sequence, the level sequence's playback range, and the viewport's look, to generate frames. Several different types of quick renders are available -- see the options drop-down.");
				})
			),
			FSlateIcon(FMovieRenderPipelineStyle::Get().GetStyleSetName(), "MovieRenderPipeline.QuickRender.Icon.Toolbar")
		);
	
	Section.AddEntry(QuickRenderLaunchButton);

	const FToolMenuEntry QuickRenderOptionsButton = FToolMenuEntry::InitComboButton(
		"QuickRenderOptions",
		FUIAction(),
		FOnGetContent::CreateStatic(&FMoviePipelineQuickRenderMenu::GenerateQuickRenderOptionsMenu),
		LOCTEXT("QuickRenderOptionsLabel", "Quick Render Options"),
		LOCTEXT("QuickRenderOptionsToolTip", "Quick Render Options"),
		TAttribute<FSlateIcon>(),
		true
	);

	Section.AddEntry(QuickRenderOptionsButton);
}

void FMoviePipelineQuickRenderMenu::RemoveQuickRenderButtonToolMenu(UToolMenu* InMenu)
{
	if (!InMenu)
	{
		return;
	}
	
	if (InMenu->FindSection(QuickRenderToolbarId))
	{
		InMenu->RemoveSection(QuickRenderToolbarId);
	}
}

void FMoviePipelineQuickRenderMenu::LoadQuickRenderSettings()
{
	QuickRenderSettings = TStrongObjectPtr(UMovieGraphQuickRenderSettings::GetSavedQuickRenderSettings());
}

void FMoviePipelineQuickRenderMenu::QuickRenderButtonPressed()
{
	LoadQuickRenderSettings();

	if (QuickRenderSettings->QuickAccessButtonMode == EMovieGraphQuickRenderButtonMode::QuickRender)
	{
		// The settings window will have its own Render button, so don't perform the render if showing the settings first
		if (QuickRenderSettings->bShowSettingsBeforeQuickRender)
		{
			OpenQuickRenderSettingsWindow(FToolMenuContext());
		}
		else
		{
			FMovieGraphQuickRender::BeginQuickRender(*QuickRenderSettings);
		}
	}
	else
	{
		// If there's an existing Movie Render Queue tab open, try to do a render with what's in the queue. Otherwise, just open the MRQ editor tab.
		if (FGlobalTabmanager::Get()->FindExistingLiveTab(IMovieRenderPipelineEditorModule::MoviePipelineQueueTabName))
		{
			if (!UE::MovieRenderPipelineEditor::Private::PerformLocalRender())
			{
				FMessageDialog::Open(
					EAppMsgType::Ok,
					LOCTEXT("UnableToStartLocalRender", "Unable to start local render. Make sure a job is present in the queue, a render is not currently running, and an executor is specified in Project Settings."));
			}
		}
		else
		{
			FGlobalTabmanager::Get()->TryInvokeTab(IMovieRenderPipelineEditorModule::MoviePipelineQueueTabName);
		}
	}
}

TSharedRef<SWidget> FMoviePipelineQuickRenderMenu::GenerateQuickRenderOptionsMenu()
{
	static const FName MenuName("MoviePipeline.QuickRenderOptionsMenu");

	LoadQuickRenderSettings();

	if (!UToolMenus::Get()->IsMenuRegistered(MenuName))
	{
		UToolMenu* Menu = UToolMenus::Get()->RegisterMenu(MenuName);

		GenerateModesMenuSection(Menu);
		GenerateQuickRenderMenuSection(Menu);
		GenerateQuickRenderConfigurationMenuSection(Menu);
		GenerateCreateMenuSection(Menu);
		GenerateSettingsMenuSection(Menu);
	}
	
	return UToolMenus::Get()->GenerateWidget(MenuName, FToolMenuContext());
}

void FMoviePipelineQuickRenderMenu::OpenQuickRenderSettingsWindow(const FToolMenuContext& InToolMenuContext)
{
	LoadQuickRenderSettings();
	
	if (const TSharedPtr<SWindow> SettingsWindow = WeakQuickRenderSettingsWindow.Pin())
	{
		SettingsWindow->DrawAttention(FWindowDrawAttentionParameters());
		return;
	}

	// Init the settings categories
	QuickRenderSettingsCategories.Empty();
	const UEnum* SettingsCategoryEnum = StaticEnum<EMovieGraphQuickRenderSettingsCategory>();
	for (int32 EnumIndex = 0; EnumIndex < SettingsCategoryEnum->NumEnums() - 1; ++EnumIndex)	// -1 to avoid MAX
	{
		QuickRenderSettingsCategories.Add(MakeShared<FName>(SettingsCategoryEnum->GetNameByIndex(EnumIndex)));
	}
	
	// Update the graph preset's variable assignments in case the graph was updated since the last time the window opened
	MoviePipeline::RefreshVariableAssignments(QuickRenderSettings->GraphPreset.LoadSynchronous(), QuickRenderSettings->GraphVariableAssignments, QuickRenderSettings.Get());

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bShowPropertyMatrixButton = false;
	DetailsViewArgs.bCustomNameAreaLocation = false;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.ViewIdentifier = "MoviePipelineQuickRenderSettings";
	DetailsViewArgs.bLockable = false;

	// Create the details panel and display the quick render settings
	const TSharedPtr<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->RegisterInstancedCustomPropertyLayout(
		UMovieGraphQuickRenderSettings::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FMovieGraphQuickRenderSettingsCustomization::MakeInstance));
	DetailsView->SetObject(QuickRenderSettings.Get());
	
	const TSharedRef<SWindow> QuickRenderSettingsWindow = SNew(SWindow)
		.Title(LOCTEXT("QuickRenderSettingsWindow_Title", "Quick Render"))
		.SupportsMaximize(false)
		.ClientSize(FVector2D(600.f, 510.f))
		.Content()
		[
			SNew(SVerticalBox)
			
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			[
				GenerateQuickRenderSettingsWindowToolbar()
			]

			+ SVerticalBox::Slot()
			[
				DetailsView.ToSharedRef()
			]
		];

	if (const TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(QuickRenderSettingsWindow, RootWindow.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(QuickRenderSettingsWindow);
	}

	WeakQuickRenderSettingsWindow = QuickRenderSettingsWindow;
}

TSharedRef<SWidget> FMoviePipelineQuickRenderMenu::GenerateQuickRenderSettingsWindowToolbar()
{
	FToolBarBuilder ToolbarBuilder(TSharedPtr<const FUICommandList>(), FMultiBoxCustomization::None);
	ToolbarBuilder.BeginSection("Quick Render");
	ToolbarBuilder.AddWidget(
		SNew(SComboBox<TSharedPtr<FName>>)
		.OptionsSource(&FMoviePipelineQuickRenderMenu::QuickRenderSettingsCategories)
		.IsEnabled(false)	// TODO: Enable once settings categories are implemented
		.OnGenerateWidget_Lambda([](TSharedPtr<FName> InItem)
		{
			return
				SNew(STextBlock)
				.Text_Lambda([InItem]()
				{
					const int64 SettingsCategory = StaticEnum<EMovieGraphQuickRenderSettingsCategory>()->GetValueByName(*InItem);

					return StaticEnum<EMovieGraphQuickRenderSettingsCategory>()->GetDisplayNameTextByValue(SettingsCategory);
				});
		})
		.OnSelectionChanged_Lambda([](TSharedPtr<FName> InSelectedItem, ESelectInfo::Type)
		{
			QuickRenderSettings->SettingsCategory = static_cast<EMovieGraphQuickRenderSettingsCategory>(
				StaticEnum<EMovieGraphQuickRenderSettingsCategory>()->GetValueByName(*InSelectedItem));
		})
		[
			SNew(STextBlock)
			.Text_Lambda([]()
			{
				return StaticEnum<EMovieGraphQuickRenderSettingsCategory>()->GetDisplayNameTextByValue(static_cast<int64>(QuickRenderSettings->SettingsCategory));
			})
		]);

	ToolbarBuilder.AddWidget(
		SNew(SActionButton)
		.Text(LOCTEXT("QuickRenderSettingsWindow_ApplyModeButtonText", "Apply"))
		.Icon(FAppStyle::Get().GetBrush("MaterialEditor.Apply"))
		.ActionButtonType(EActionButtonType::Simple)
		.IsEnabled(false)	// TODO: Enable once settings categories are implemented
		.OnClicked_Lambda([]()
		{
			// TODO: Apply the mode setting
			return FReply::Handled();
		}));

	ToolbarBuilder.AddWidget(
		SNew(SActionButton)
		.Text(LOCTEXT("QuickRenderSettingsWindow_QuickRenderButtonText", "Quick Render"))
		.Icon(FAppStyle::Get().GetBrush("LevelEditor.OpenCinematic"))
		.ActionButtonType(EActionButtonType::Primary)
		.OnClicked_Lambda([]()
		{
			FMovieGraphQuickRender::BeginQuickRender(*QuickRenderSettings);
			return FReply::Handled();
		}),
		NAME_None, false, HAlign_Right);

	ToolbarBuilder.EndSection();

	return ToolbarBuilder.MakeWidget();
}

void FMoviePipelineQuickRenderMenu::GenerateModesMenuSection(UToolMenu* InMenu)
{
	FToolMenuSection& Section = InMenu->AddSection("MoviePipelineQuickRenderModes", LOCTEXT("QuickRenderModesSection", "Modes"));

	auto AddModeAction = [&Section](const FName& InName, const FText& InLabel, const FText& InToolTip, const FSlateIcon& InIcon, EMovieGraphQuickRenderButtonMode CheckedValue)
	{
		FToolUIAction NewAction;
		NewAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([CheckedValue](const FToolMenuContext&)
		{
			QuickRenderSettings->QuickAccessButtonMode = CheckedValue;
			QuickRenderSettings->PostEditChange();
		});
		NewAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([](const FToolMenuContext&) { return true; });
		NewAction.GetActionCheckState = FToolMenuGetActionCheckState::CreateLambda([CheckedValue](const FToolMenuContext&)
		{
			return (QuickRenderSettings->QuickAccessButtonMode == CheckedValue)
				? ECheckBoxState::Checked
				: ECheckBoxState::Unchecked;
		});
		Section.AddMenuEntry(InName, InLabel, InToolTip, InIcon, NewAction, EUserInterfaceActionType::RadioButton);
	};

	AddModeAction(
		FName("QuickRender_MovieRenderQueueMode"),
		LOCTEXT("QuickRenderMode_MovieRenderQueueLabel", "Movie Render Queue"),
		LOCTEXT("QuickRenderMode_MovieRenderQueueToolTip", "Render with Movie Render Queue"),
		FSlateIcon(FAppStyle::Get().GetStyleSetName(), "LevelEditor.OpenCinematic"),
		EMovieGraphQuickRenderButtonMode::NormalMovieRenderQueue);

	AddModeAction(
		FName("QuickRender_QuickRenderMode"),
		LOCTEXT("QuickRenderMode_QuickRenderLabel", "Quick Render"),
		LOCTEXT("QuickRenderMode_QuickRenderToolTip", "Render with Quick Render"),
		FSlateIcon(FAppStyle::Get().GetStyleSetName(), "LevelEditor.OpenCinematic"),
		EMovieGraphQuickRenderButtonMode::QuickRender);
}

void FMoviePipelineQuickRenderMenu::GenerateQuickRenderMenuSection(UToolMenu* InMenu)
{
	FToolMenuSection& Section = InMenu->AddSection("MoviePipelineQuickRenderType", LOCTEXT("QuickRenderType", "Quick Render"));

	auto AddQuickRenderModeAction = [&Section](const FName& InName, const FText& InLabel, const FText& InToolTip, const FSlateIcon& InIcon, EMovieGraphQuickRenderMode CheckedValue)
	{
		FToolUIAction NewAction;
		NewAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([CheckedValue](const FToolMenuContext&)
		{
			QuickRenderSettings->QuickRenderMode = CheckedValue;
			QuickRenderSettings->PostEditChange();
		});
		NewAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([](const FToolMenuContext&) { return true; });
		NewAction.GetActionCheckState = FToolMenuGetActionCheckState::CreateLambda([CheckedValue](const FToolMenuContext&)
		{
			return (QuickRenderSettings->QuickRenderMode == CheckedValue)
				? ECheckBoxState::Checked
				: ECheckBoxState::Unchecked;
		});
		Section.AddMenuEntry(InName, InLabel, InToolTip, InIcon, NewAction, EUserInterfaceActionType::RadioButton);
	};

	AddQuickRenderModeAction(
		FName("QuickRender_CurrentSequence"),
		LOCTEXT("QuickRender_CurrentSequenceLabel", "Current Sequence"),
		LOCTEXT("QuickRender_CurrentSequenceToolTip", "Render the sequence that is currently active in Sequencer."),
		FSlateIcon("LevelSequenceEditorStyle", "LevelSequenceEditor.CreateNewLevelSequenceInLevel"),
		EMovieGraphQuickRenderMode::CurrentSequence);

	// The "Current Shot at Playhead" mode is disabled for now, may be added in the future.
	/*AddQuickRenderModeAction(
		FName("QuickRender_CurrentShotAtPlayhead"),
		LOCTEXT("QuickRender_CurrentShotAtPlayheadLabel", "Current Shot at Playhead"),
		LOCTEXT("QuickRender_CurrentShotAtPlayheadToolTip", "Render the current shot starting at the playhead."),
		FSlateIcon("LevelSequenceEditorStyle", "LevelSequenceEditor.CreateNewLevelSequenceWithShotsInLevel"),
		EMovieGraphQuickRenderMode::CurrentShotAtPlayhead);*/

	AddQuickRenderModeAction(
		FName("QuickRender_CurrentViewport"),
		LOCTEXT("QuickRender_CurrentViewportLabel", "Current Viewport"),
		LOCTEXT("QuickRender_CurrentViewportToolTip", "Render the current viewport."),
		FSlateIcon(FAppStyle::Get().GetStyleSetName(), "LevelEditor.Tabs.Viewports"),
		EMovieGraphQuickRenderMode::CurrentViewport);

	AddQuickRenderModeAction(
		FName("QuickRender_SelectedCameras"),
		LOCTEXT("QuickRender_SelectedCamerasLabel", "Selected Camera(s)"),
		LOCTEXT("QuickRender_SelectedCamerasToolTip", "Render the selected cameras."),
		FSlateIcon(FAppStyle::Get().GetStyleSetName(), "ClassIcon.CameraActor"),
		EMovieGraphQuickRenderMode::SelectedCameras);

	AddQuickRenderModeAction(
		FName("QuickRender_UseViewportCamera"),
		LOCTEXT("QuickRender_UseViewportCameraLabel", "Use Viewport Camera in Sequence"),
		LOCTEXT("QuickRender_UseViewportCameraToolTip", "Use the current viewport camera in the active level sequence."),
		FSlateIcon(FAppStyle::Get().GetStyleSetName(), "ClassIcon.CameraActor"),
		EMovieGraphQuickRenderMode::UseViewportCameraInSequence);
}

void FMoviePipelineQuickRenderMenu::GenerateQuickRenderConfigurationMenuSection(UToolMenu* InMenu)
{
	FToolMenuSection& Section = InMenu->AddSection("MoviePipelineQuickRenderConfiguration", LOCTEXT("QuickRenderConfiguration", "Quick Render Configuration"));
	
	Section.AddEntry(FToolMenuEntry::InitWidget(
		"QuickRenderConfiguration",
		SNew(SBox)
		.Padding(FMargin(16.f, 3.f))
		[
			SNew(SRichTextBlock)
			.TextStyle(FAppStyle::Get(), "NormalText.Subdued")
			.Text_Lambda([]()
			{
				// Generate "Configuration" text
				const FText GraphName = !QuickRenderSettings->GraphPreset.IsNull()
					? FText::FromString(QuickRenderSettings->GraphPreset.GetAssetName())
					: LOCTEXT("QuickRenderConfigMenu_InvalidGraph", "Invalid");
				
				// Generate "After Render" text
				const FText AfterRender = (QuickRenderSettings->PostRenderBehavior == EMovieGraphQuickRenderPostRenderActionType::PlayRenderOutput)
					? LOCTEXT("QuickRenderConfigMenu_PlayRenderOutput", "Play Render Output")
					: LOCTEXT("QuickRenderConfigMenu_DoNothing", "Do Nothing");
				
				// Generate "Viewport Look" text
				const EMovieGraphQuickRenderViewportLookFlags ViewportLookFlags = static_cast<EMovieGraphQuickRenderViewportLookFlags>(QuickRenderSettings->ViewportLookFlags);
				TArray<FText> ViewportFlags;
				if (EnumHasAnyFlags(ViewportLookFlags, EMovieGraphQuickRenderViewportLookFlags::Ocio))
				{
					ViewportFlags.Add(LOCTEXT("QuickRenderConfigMenu_OCIO", "OCIO"));
				}
				if (EnumHasAnyFlags(ViewportLookFlags, EMovieGraphQuickRenderViewportLookFlags::ShowFlags))
				{
					ViewportFlags.Add(LOCTEXT("QuickRenderConfigMenu_ShowFlags", "Show Flags"));
				}
				if (EnumHasAnyFlags(ViewportLookFlags, EMovieGraphQuickRenderViewportLookFlags::ViewMode))
				{
					ViewportFlags.Add(LOCTEXT("QuickRenderConfigMenu_ViewMode", "View Mode"));
				}
				if (ViewportLookFlags == EMovieGraphQuickRenderViewportLookFlags::None)
				{
					ViewportFlags.Add(LOCTEXT("QuickRenderConfigMenu_DontApply", "Don't Apply"));
				}
				
				// Generate "Sequencer Frame Range" text
				const FText SequencerFrameRange = StaticEnum<EMovieGraphQuickRenderFrameRangeType>()->GetDisplayNameTextByValue(static_cast<int64>(QuickRenderSettings->FrameRangeType));

				// TODO: Add in graph variables summary as well (although this might make a summary that's too long in some cases)
				FText ConfigurationSummaryText = FText::Format(
					LOCTEXT("QuickRenderConfigurationSummary", "Configuration: <RichTextBlock.BoldHighlight>{0}</>\nAfter Render: {1}\nApply Viewport Look: {2}\nSequencer Frame Range: {3}"),
					{
						GraphName,
						AfterRender,
						FText::Join(LOCTEXT("CommaDelim", ", "), ViewportFlags),
						SequencerFrameRange,
					});

				return ConfigurationSummaryText;
			})
			.LineHeightPercentage(1.3f)
		],
		FText::GetEmpty()
	));
}

void FMoviePipelineQuickRenderMenu::GenerateCreateMenuSection(UToolMenu* InMenu)
{
	FToolMenuSection& Section = InMenu->AddSection("MoviePipelineQuickRenderCreate", LOCTEXT("QuickRenderCreate", "Create"));
		
	FToolUIAction CreateSequenceAction;
	CreateSequenceAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([](const FToolMenuContext&) { return; });
	CreateSequenceAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([](const FToolMenuContext&) { return true; });
	Section.AddMenuEntry(
		"QuickRender_CreateSequenceFromCurrentViewport",
		LOCTEXT("QuickRender_CreateSequenceFromCurrentViewportLabel", "Create Sequence from Current Viewport"),
		LOCTEXT("QuickRender_CreateSequenceFromCurrentViewportToolTip", "Create a sequence from the current viewport."),
		FSlateIcon(),
		CreateSequenceAction);
}

void FMoviePipelineQuickRenderMenu::GenerateSettingsMenuSection(UToolMenu* InMenu)
{
	FToolMenuSection& Section = InMenu->AddSection("MoviePipelineQuickRenderSettings");

	Section.AddSeparator("SettingsSeparator");

	FToolUIAction ShowSettingsAction;
        ShowSettingsAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([](const FToolMenuContext&)
        {
			QuickRenderSettings->bShowSettingsBeforeQuickRender = !QuickRenderSettings->bShowSettingsBeforeQuickRender;
        	QuickRenderSettings->PostEditChange();
        });
        ShowSettingsAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([](const FToolMenuContext&) { return true; });
        ShowSettingsAction.GetActionCheckState = FToolMenuGetActionCheckState::CreateLambda([](const FToolMenuContext&)
        {
            return QuickRenderSettings->bShowSettingsBeforeQuickRender
				? ECheckBoxState::Checked
				: ECheckBoxState::Unchecked;
        });
        Section.AddMenuEntry(
            "QuickRender_ShowSettingsBefore",
            LOCTEXT("QuickRender_ShowSettingsBeforeLabel", "Show Settings Before Quick Render"),
            LOCTEXT("QuickRender_ShowSettingsBeforeToolTip", "Show the quick render settings before starting a quick render."),
            FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.OpenInExternalEditor"),
            ShowSettingsAction,
            EUserInterfaceActionType::ToggleButton);

	FToolUIAction OpenSettingsAction;
	OpenSettingsAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&FMoviePipelineQuickRenderMenu::OpenQuickRenderSettingsWindow);
	OpenSettingsAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([](const FToolMenuContext&) { return true; });
	Section.AddMenuEntry(
		"QuickRender_OpenSettings",
		LOCTEXT("QuickRender_OpenSettingsLabel", "Quick Render Settings"),
		LOCTEXT("QuickRender_OpenSettingsToolTip", "Open the quick render settings."),
		FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.Settings"),
		OpenSettingsAction);
}

#undef LOCTEXT_NAMESPACE