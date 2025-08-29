// Copyright Epic Games, Inc. All Rights Reserved.

#include "SHomeScreen.h"

#include "DesktopPlatformModule.h"
#include "Editor.h"
#include "Frame/RootWindowLocation.h"
#include "GameProjectGenerationModule.h"
#include "GameProjectUtils.h"
#include "HomeScreenWeb.h"
#include "HttpModule.h"
#include "HttpRetrySystem.h"
#include "IWebBrowserWindow.h"
#include "Misc/StringOutputDevice.h"
#include "Settings/EditorSettings.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "SWebBrowser.h"
#include "TimerManager.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SWidget.h"

#define LOCTEXT_NAMESPACE "SHomeScreen"

SHomeScreen::SHomeScreen()
{
	if (!HttpRetryManager.IsValid())
	{
		HttpRetryManager = MakeShared<FHttpRetrySystem::FManager>(
			FHttpRetrySystem::FRetryLimitCountSetting(3),
			FHttpRetrySystem::FRetryTimeoutRelativeSecondsSetting(3));
	}

	if (GEditor && GEditor->IsTimerManagerValid())
	{
		constexpr float TimerManagerCallRate = 5.f;
		constexpr bool bLoop = true;

		GEditor->GetTimerManager()->SetTimer(
			CheckInternetConnectionTimerHandle,
			FTimerDelegate::CreateLambda([this] ()
				{
					if (bIsRequestFinished)
					{
						if (bIsConnected || bForceRetry)
						{
							bForceRetry = false;
							TimerManagerCountOnceDisconnected = 0;
							CheckInternetConnection();
						}
						else
						{
							// When disconnected retry connection less times than when you are connected
							TimerManagerCountOnceDisconnected += 1;
							bForceRetry = TimerManagerCountOnceDisconnected == MaxTimerManagerCountOnceDisconnectedBeforeRetry;
						}
					}
				}),
				TimerManagerCallRate,
				bLoop);
	}
}

SHomeScreen::~SHomeScreen()
{
	SaveSettings();

	if (GEditor && GEditor->IsTimerManagerValid())
	{
		GEditor->GetTimerManager()->ClearTimer(CheckInternetConnectionTimerHandle);
	}

	if (WebObject.IsValid())
	{
		WebObject->OnNavigationChanged().RemoveAll(this);
	}
}

void SHomeScreen::Construct(const FArguments& InArgs, const TSharedPtr<SWebBrowser> InWebBrowser, const TWeakObjectPtr<UHomeScreenWeb> InWebObject)
{
	WebBrowser = InWebBrowser;
	WebObject = InWebObject;
	if (WebObject.IsValid())
	{
		WebObject->OnNavigationChanged().AddSP(this, &SHomeScreen::OnNavigateToSection);
	}

	AutoLoadProjectComboBoxSelection = EAutoLoadProject::HomeScreen;
	MainHomeSelection = EMainSectionMenu::Home;

	LoadSettings();

	// Main Section CheckBoxes
	CreateMainSectionCheckBox(HomeCheckBox, EMainSectionMenu::Home, LOCTEXT("ProjectHomeHome", "Home"), FAppStyle::GetBrush("HomeScreen.Home"));
	CreateMainSectionCheckBox(NewsCheckBox, EMainSectionMenu::News, LOCTEXT("ProjectHomeNews", "News"), FAppStyle::GetBrush("HomeScreen.News"));
	CreateMainSectionCheckBox(GettingStartedCheckBox, EMainSectionMenu::GettingStarted, LOCTEXT("ProjectHomeGettingStarted", "Getting Started"), FAppStyle::GetBrush("HomeScreen.Rocket"));
	CreateMainSectionCheckBox(SampleProjectsCheckBox, EMainSectionMenu::SampleProjects, LOCTEXT("ProjectHomeSampleProjects", "Sample Projects"), FAppStyle::GetBrush("HomeScreen.Archive"));

	// Documentation and Community Buttons
	CreateResourceButtons(ForumsButton, TEXT("https://forums.unrealengine.com/categories?tag=unreal-engine"),
		LOCTEXT("ProjectHomeForumsButton", "Forums"), FAppStyle::GetBrush("HomeScreen.Forum"));
	CreateResourceButtons(DocumentationButton, TEXT("https://dev.epicgames.com/documentation/en-us/unreal-engine/unreal-engine-5-6-documentation"),
		LOCTEXT("ProjectHomeDocumentation", "Documentation"), FAppStyle::GetBrush("HomeScreen.Documentation"));
	CreateResourceButtons(TutorialsButton, TEXT("https://dev.epicgames.com/community/unreal-engine/learning"),
		LOCTEXT("ProjectHomeTutorialsButton", "Tutorials"), FAppStyle::GetBrush("HomeScreen.Tutorial"));
	CreateResourceButtons(RoadmapButton, TEXT("https://portal.productboard.com/epicgames/1-unreal-engine-public-roadmap/tabs/109-unreal-engine-5-5"),
		LOCTEXT("ProjectHomeRoadmapButton", "Roadmap"), FAppStyle::GetBrush("HomeScreen.Roadmap"));
	CreateResourceButtons(ReleaseNotesButton, TEXT("https://dev.epicgames.com/documentation/en-us/unreal-engine/unreal-engine-5-6-release-notes"),
		LOCTEXT("ProjectHomeReleaseNotesButton", "Release Notes"), FAppStyle::GetBrush("HomeScreen.ReleaseNotes"));

	// Social Media Buttons
	TSharedPtr<SButton> FacebookButton;
	TSharedPtr<SButton> TwitterButton;
	TSharedPtr<SButton> YouTubeButton;
	TSharedPtr<SButton> TwitchButton;
	TSharedPtr<SButton> InstagramButton;

	CreateSocialMediaButtons(FacebookButton, TEXT("https://www.facebook.com/unrealengine"), FAppStyle::GetBrush("SocialMedia.Facebook"));
	CreateSocialMediaButtons(TwitterButton, TEXT("https://twitter.com/unrealengine"), FAppStyle::GetBrush("SocialMedia.Twitter"));
	CreateSocialMediaButtons(YouTubeButton, TEXT("https://www.youtube.com/c/unrealengine"), FAppStyle::GetBrush("SocialMedia.YouTube"));
	CreateSocialMediaButtons(TwitchButton, TEXT("https://www.twitch.tv/unrealengine"), FAppStyle::GetBrush("SocialMedia.Twitch"));
	CreateSocialMediaButtons(InstagramButton, TEXT("https://www.instagram.com/unrealengine/"), FAppStyle::GetBrush("SocialMedia.Instagram"));

	// Project Browser
	ProjectBrowser = FGameProjectGenerationModule::Get().CreateProjectBrowser(false, false);

	// Check for internet connection on startup
	CheckInternetConnection();

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("HomeScreen.Background"))
		.Padding(0.f)
		[
			SNew(SHorizontalBox)

			// New Project Section
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				.Padding(8.f)
				[
					// Title Icon
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					.Padding(0.f, 32.f)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("HomeScreen.UnrealLogo"))
					]

					// Create and MyFolder Buttons
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(8.f, 0.f, 8.f, 8.f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "HomeScreen.CreateNewProjectButton")
						.OnClicked(this, &SHomeScreen::OnCreateProjectDialog, /** bInAllowProjectOpening */false, /** bInAllowProjectCreation */true)
						.HAlign(HAlign_Center)
						[
							SNew(SHorizontalBox)

							+ SHorizontalBox::Slot()
							.AutoWidth()
							.Padding(0.f, 0.f, 8.f, 0.f)
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush("HomeScreen.PlusCircle"))
								.ColorAndOpacity(FStyleColors::Black)
							]

							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("ProjectHomeCreateNewProject", "New Project"))
							]
						]
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(8.f, 0.f, 8.f, 0.f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "HomeScreen.MyFolderButton")
						.OnClicked(this, &SHomeScreen::OnCreateProjectDialog, /** bInAllowProjectOpening */true, /** bInAllowProjectCreation */false)
						.HAlign(HAlign_Center)
						[
							SNew(SHorizontalBox)

							+ SHorizontalBox::Slot()
							.AutoWidth()
							.Padding(0.f, 0.f, 8.f, 0.f)
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush("HomeScreen.FolderOpen"))
							]

							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("ProjectHomeMyProjects", "My Projects"))
							]
						]
					]

					// Main Home Section
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(8.f, 16.f)
					[
						SNew(SVerticalBox)

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							HomeCheckBox.ToSharedRef()
						]
					
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							NewsCheckBox.ToSharedRef()
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							GettingStartedCheckBox.ToSharedRef()
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SampleProjectsCheckBox.ToSharedRef()
						]
					]

					// Documentation and Community Section
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(8.f, 0.f, 8.f, 4.f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ResourceAndCommunity", "Resources & Community"))
						.Font(FAppStyle::GetFontStyle("BoldFont"))
						.ColorAndOpacity(FStyleColors::White)
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(16.f, 0.f)
					[
						SNew(SVerticalBox)

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							ForumsButton.ToSharedRef()
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							DocumentationButton.ToSharedRef()
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							TutorialsButton.ToSharedRef()
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							RoadmapButton.ToSharedRef()
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							ReleaseNotesButton.ToSharedRef()
						]
					]

					// Load on Startup Section
					+ SVerticalBox::Slot()
					.VAlign(VAlign_Bottom)
					.FillHeight(1.f)
					[
						SNew(SVerticalBox)

						+ SVerticalBox::Slot()
						.Padding(16.f, 0.f, 16.f, 16.f)
						[
							SNew(SBorder)
							.Clipping(EWidgetClipping::ClipToBounds)
							.BorderImage(FAppStyle::GetBrush("HomeScreen.NoInternet.Border"))
							.Padding(16.f)
							.Visibility_Lambda([this]()
							{
								return bIsConnected ? EVisibility::Collapsed : EVisibility::Visible;
							})
							[
								SNew(SVerticalBox)

								+ SVerticalBox::Slot()
								.AutoHeight()
								.Padding(0.f, 0.f, 0.f, 16.f)
								.HAlign(HAlign_Left)
								[
									SNew(SBox)
									.WidthOverride(24.f)
									.HeightOverride(24.f)
									[
										SNew(SWidgetSwitcher)
										.WidgetIndex(this, &SHomeScreen::GetNoInternetIconIndex)

										+ SWidgetSwitcher::Slot()
										[
											SNew(SImage)
											.Image(FAppStyle::GetBrush("HomeScreen.NoInternet.Icon"))
										]

										+ SWidgetSwitcher::Slot()
										[
											SNew(SCircularThrobber)
											.NumPieces(8)
											.Period(1.2f)
											.Radius(12.f)
										]
									]
								]

								+ SVerticalBox::Slot()
								.FillHeight(0.5f)
								.Padding(0.f, 0.f, 0.f, 16.f)
								[
									SNew(STextBlock)
									.Font(FAppStyle::GetFontStyle("BoldFont"))
									.Text(LOCTEXT("HomeScreenNoInternet", "No Internet Connection"))
									.ColorAndOpacity(FStyleColors::White)
								]

								+ SVerticalBox::Slot()
								.FillHeight(1.f)
								[
									SNew(SButton)
									.HAlign(HAlign_Center)
									.ButtonStyle(FAppStyle::Get(), "HomeScreen.MyFolderButton")
									.Text(LOCTEXT("HomeScreenReconnect", "Reconnect"))
									.OnClicked(this, &SHomeScreen::OnInternetConnectionRetried)
								]
							]
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(16.f, 0.f)
						.HAlign(HAlign_Left)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ProjectHomeLoad", "Load on Startup"))
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(16.f, 8.f, 16.f, 36.f)
						[
							SAssignNew(AutoLoadProjectComboBox, SComboButton)
							.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("HomeScreen.ComboButton"))
							.MenuPlacement(EMenuPlacement::MenuPlacement_CenteredAboveAnchor)
							.HasDownArrow(true)
							.ButtonContent()
							[
								SNew(STextBlock)
								.Text(this, &SHomeScreen::GetAutoLoadProjectComboBoxLabelText)
								.ColorAndOpacity_Lambda([this] ()
								{
									if (AutoLoadProjectComboBox.IsValid() && AutoLoadProjectComboBox->IsHovered())
									{
										return FStyleColors::White;
									}
									return FStyleColors::Foreground;
								})
							]
							.MenuContent()
							[
								CreateComboButtonMenuContentWidget()
							]
						]

						// Social Media Section
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(46.f, 0.f)
						[
							SNew(SHorizontalBox)

							+ SHorizontalBox::Slot()
							.AutoWidth()
							.Padding(4.f, 0.f)
							[
								FacebookButton.ToSharedRef()
							]

							+ SHorizontalBox::Slot()
							.AutoWidth()
							.Padding(4.f, 0.f)
							[
								TwitterButton.ToSharedRef()
							]

							+ SHorizontalBox::Slot()
							.AutoWidth()
							.Padding(4.f, 0.f)
							[
								YouTubeButton.ToSharedRef()
							]

							+ SHorizontalBox::Slot()
							.AutoWidth()
							.Padding(4.f, 0.f)
							[
								TwitchButton.ToSharedRef()
							]

							+ SHorizontalBox::Slot()
							.AutoWidth()
							.Padding(4.f, 0.f)
							[
								InstagramButton.ToSharedRef()
							]
						]
					]
				]
			]

			// Web Api
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex_Lambda([this] ()
				{
					return MainHomeSelection == EMainSectionMenu::Home ? 0 : 1;
				})

				+ SWidgetSwitcher::Slot()
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)

						+ SHorizontalBox::Slot()
						.FillWidth(0.125f)
						[
							SNew(SSpacer)
						]

						+ SHorizontalBox::Slot()
						.FillWidth(0.75f)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.Padding(0.f, 64.f, 0.f, 16.f)
							[
								SNew(SHorizontalBox)
							
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(0.f, 0.f, 8.f, 0.f)
								[
									SNew(STextBlock)
									.Text(LOCTEXT("RecentProjects", "Recent Projects"))
									.Font(FAppStyle::GetFontStyle("HomeScreen.RecentProjectFont"))
									.ColorAndOpacity(FStyleColors::White)
								]
							
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								[
									SNew(SButton)
									.ButtonStyle(FAppStyle::Get(), "HomeScreen.SeeAllProjectsButton")
									.OnClicked(this, &SHomeScreen::OnCreateProjectDialog, /** bInAllowProjectOpening */true, /** bInAllowProjectCreation */false)
									.Text(LOCTEXT("SeeAllProjects", "See All Projects"))
								]
							]

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(SBorder)
								.Clipping(EWidgetClipping::ClipToBounds)
								.BorderImage(FAppStyle::GetBrush("HomeScreen.RecentProjects.Background"))
								.Padding(16.f)
								[
									SNew(SVerticalBox)

									+ SVerticalBox::Slot()
									[
										SNew(SBox)
										.HeightOverride(172.f)
										.Padding(0.f)
										[
												ProjectBrowser.ToSharedRef()
										]
									]
								]
							]
						]

						+ SHorizontalBox::Slot()
						.FillWidth(0.125f)
						[
							SNew(SSpacer)
						]
					]

					+ SVerticalBox::Slot()
					.FillHeight(1.f)
					[
						WebBrowser.ToSharedRef()
					]
				]

				+ SWidgetSwitcher::Slot()
				[
					WebBrowser.ToSharedRef()
				]
			]
		]
	];

	OnMainHomeSectionChanged(ECheckBoxState::Checked, MainHomeSelection);
}

FReply SHomeScreen::OnCreateProjectDialog(bool bInAllowProjectOpening, bool bInAllowProjectCreation)
{
	FRootWindowLocation DefaultWindowLocation;

	FText Title = LOCTEXT("ProjectBrowserTitle", "Unreal Project Browser");
	FText ToolTip = LOCTEXT("ProjectBrowserTitleToolTip", "Close Unreal Project Browser");
	if (bInAllowProjectCreation)
	{
		Title = LOCTEXT("ProjectCreationTitle", "Unreal Project Creation");
		ToolTip = LOCTEXT("ProjectCreationTitleToolTip", "Close Unreal Project Creation");
	}

	const TSharedRef<SWindow> NewProjectWindow = SNew(SWindow)
		.AutoCenter(EAutoCenter::PreferredWorkArea)
		.Title(Title)
		.CloseButtonToolTipText(ToolTip)
		.IsInitiallyMaximized(false)
		.ScreenPosition(DefaultWindowLocation.ScreenPosition)
		.ClientSize(DefaultWindowLocation.WindowSize)
		.CreateTitleBar(true)
		.SizingRule(ESizingRule::UserSized)
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	NewProjectWindow->SetContent(FGameProjectGenerationModule::Get().CreateGameProjectDialog(bInAllowProjectOpening, bInAllowProjectCreation));
	FSlateApplication::Get().AddModalWindow(NewProjectWindow, nullptr);
	
	return FReply::Handled();
}

FReply SHomeScreen::OnSocialMediaClicked(FString InURL)
{
	FPlatformProcess::LaunchURL(*InURL, nullptr, nullptr);
	return FReply::Handled();
}

ECheckBoxState SHomeScreen::IsMainHomeSectionChecked(EMainSectionMenu InMainHomeSelection) const
{
	return MainHomeSelection == InMainHomeSelection ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SHomeScreen::OnMainHomeSectionChanged(ECheckBoxState InCheckBoxState, EMainSectionMenu InMainHomeSelection)
{
	FString URL = TEXT("");
	switch (InMainHomeSelection)
	{
	case EMainSectionMenu::News:
		MainHomeSelection = EMainSectionMenu::News;
		URL = TEXT("https://www.unrealengine.com/en-US/feed");
		break;
	case EMainSectionMenu::GettingStarted:
		MainHomeSelection = EMainSectionMenu::GettingStarted;
		URL = TEXT("https://dev.epicgames.com/community/unreal-engine/getting-started");
		break;
	case EMainSectionMenu::SampleProjects:
		MainHomeSelection = EMainSectionMenu::SampleProjects;
		URL = TEXT("https://dev.epicgames.com/community/unreal-engine/learning");
		break;
	case EMainSectionMenu::None:
	case EMainSectionMenu::Home:
	default:
		MainHomeSelection = EMainSectionMenu::Home;
		URL = TEXT("https://editor-website.ol.epicgames.net/en-US");
		break;
	}

	if (WebBrowser.IsValid())
	{
		WebBrowser->LoadURL(URL);
	}
}

void SHomeScreen::LoadSettings()
{
	int32 LoadingType;
	if (GConfig->GetInt(TEXT("HomeScreen"), TEXT("Loading"), LoadingType, GEngineIni))
	{
		// Clamp value to normal range and update loading type
		LoadingType = FMath::Clamp<int32>(LoadingType, 0, (int32)EAutoLoadProject::MAX-1);

		AutoLoadProjectComboBoxSelection = (EAutoLoadProject)LoadingType;
	}

	bool bShowHomePage;
	if (GConfig->GetBool(TEXT("HomeScreen"), TEXT("ShowHomePage"), bShowHomePage, GEngineIni))
	{
		bShowHomePageOption = bShowHomePage;
	}
}

void SHomeScreen::SaveSettings()
{
	GConfig->SetInt(TEXT("HomeScreen"), TEXT("Loading"), (int32)AutoLoadProjectComboBoxSelection, GEngineIni);
	GConfig->SetBool(TEXT("HomeScreen"), TEXT("ShowHomePage"), bShowHomePageOption, GEngineIni);
}

FReply SHomeScreen::OnAutoloadLastProjectChanged(EAutoLoadProject InAutoLoadOption)
{
	UEditorSettings *Settings = GetMutableDefault<UEditorSettings>();
	AutoLoadProjectComboBoxSelection = InAutoLoadOption;

	Settings->bLoadTheMostRecentlyLoadedProjectAtStartup = AutoLoadProjectComboBoxSelection == EAutoLoadProject::LastProject;

	// Manually trigger the property changed event so that the editor settings UI updates to reflect the change
	FProperty* AutoloadProjectProperty = FindFProperty<FProperty>(Settings->GetClass(), "bLoadTheMostRecentlyLoadedProjectAtStartup");
	if (AutoloadProjectProperty != NULL)
	{
		FPropertyChangedEvent PropertyUpdateStruct(AutoloadProjectProperty);
		Settings->PostEditChangeProperty(PropertyUpdateStruct);
	}

	SaveSettings();
	return FReply::Handled();
}

FReply SHomeScreen::OnShowHomePageWhenNewAnnouncementOptionClicked()
{
	bShowHomePageOption = !bShowHomePageOption;
	SaveSettings();
	return FReply::Handled();
}

bool SHomeScreen::IsCheckBoxCheckedOrHovered(const TSharedPtr<SCheckBox> InCheckBox) const
{
	return InCheckBox.IsValid() ? InCheckBox->IsHovered() || InCheckBox->IsChecked() : false;
}

FSlateColor SHomeScreen::GetMainSectionCheckBoxColor(const TSharedPtr<SCheckBox> InCheckBox) const
{
	return IsCheckBoxCheckedOrHovered(InCheckBox) ? FLinearColor::White : FLinearColor(1.f, 1.f, 1.f, 0.65f);
}

FSlateColor SHomeScreen::GetResourceAndSocialMediaButtonColor(const TSharedPtr<SButton> InButton) const
{
	if (InButton.IsValid() && InButton->IsHovered())
	{
		return FLinearColor::White;
	}

	return FLinearColor(1.f, 1.f, 1.f, 0.65f);
}

void SHomeScreen::CreateMainSectionCheckBox(TSharedPtr<SCheckBox>& OutCheckBox, EMainSectionMenu InMainHomeSelection, const FText& InText, const FSlateBrush* InImage)
{
	OutCheckBox = SNew(SCheckBox)
		.IsEnabled(this, &SHomeScreen::IsMainSectionEnabled, InMainHomeSelection)
		.Style(FAppStyle::Get(), "HomeScreen.MainMenuSectionButton")
		.IsChecked(this, &SHomeScreen::IsMainHomeSectionChecked, InMainHomeSelection)
		.OnCheckStateChanged(this, &SHomeScreen::OnMainHomeSectionChanged, InMainHomeSelection)
		.Padding(FMargin(8.f, 2.f));

	OutCheckBox->SetContent(
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SImage)
			.Image(InImage)
			.ColorAndOpacity(this, &SHomeScreen::GetMainSectionCheckBoxColor, OutCheckBox)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(InText)
			.ColorAndOpacity(this, &SHomeScreen::GetMainSectionCheckBoxColor, OutCheckBox)
		]);
}

void SHomeScreen::CreateResourceButtons(TSharedPtr<SButton>& OutButton, FString InLink, const FText& InText, const FSlateBrush* InImage)
{
	SAssignNew(OutButton, SButton)
	.IsEnabled(this, &SHomeScreen::IsConnectedToInternet)
	.ButtonStyle(FAppStyle::Get(), "NoBorder")
	.ContentPadding(FMargin(0.f, 2.f))
	.OnClicked(this, &SHomeScreen::OnSocialMediaClicked, InLink);

	OutButton->SetContent(
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SImage)
			.Image(InImage)
			.ColorAndOpacity(this, &SHomeScreen::GetResourceAndSocialMediaButtonColor, OutButton)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(InText)
			.ColorAndOpacity(this, &SHomeScreen::GetResourceAndSocialMediaButtonColor, OutButton)
		]);
}

void SHomeScreen::CreateSocialMediaButtons(TSharedPtr<SButton>& OutButton, FString InLink, const FSlateBrush* InImage)
{
	SAssignNew(OutButton, SButton)
	.ButtonStyle(FAppStyle::Get(), "NoBorder")
	.OnClicked(this, &SHomeScreen::OnSocialMediaClicked, InLink);

	OutButton->SetContent(
			SNew(SImage)
			.Image(InImage)
			.ColorAndOpacity(this, &SHomeScreen::GetResourceAndSocialMediaButtonColor, OutButton));
}

TSharedRef<SWidget> SHomeScreen::CreateComboButtonMenuContentWidget()
{
	return SNew(SVerticalBox)

	+ SVerticalBox::Slot()
	.AutoHeight()
	.Padding(8.f, 8.f)
	[
		SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "HomeScreen.ComboButton.MenuButton")
		.ContentPadding(FMargin(4.f, 4.f))
		.OnClicked(this, &SHomeScreen::OnAutoloadLastProjectChanged, EAutoLoadProject::HomeScreen)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Check"))
				.Visibility(this, &SHomeScreen::GetAutoLoadProjectComboBoxContentIconVisibility, EAutoLoadProject::HomeScreen)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("HomeScreenHomeTab", "Home Tab"))
				.ColorAndOpacity(FStyleColors::White)
			]
		]
	]

	+ SVerticalBox::Slot()
	.AutoHeight()
	.Padding(8.f, 0.f)
	[
		SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "HomeScreen.ComboButton.MenuButton")
		.ContentPadding(FMargin(4.f, 4.f))
		.OnClicked(this, &SHomeScreen::OnAutoloadLastProjectChanged, EAutoLoadProject::LastProject)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Check"))
				.Visibility(this, &SHomeScreen::GetAutoLoadProjectComboBoxContentIconVisibility, EAutoLoadProject::LastProject)

			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("HomeScreenMostRecentProject", "Most Recent Project"))
				.ColorAndOpacity(FStyleColors::White)
			]
		]
	]

	+ SVerticalBox::Slot()
	.AutoHeight()
	.Padding(8.f, 8.f)
	[
		SNew(SSeparator)
		.Orientation(Orient_Horizontal)
		.Thickness(1.f)
		.SeparatorImage(FAppStyle::GetBrush("WhiteBrush"))
		.ColorAndOpacity(FStyleColors::White25)
	]

	+ SVerticalBox::Slot()
	.AutoHeight()
	.Padding(8.f, 0.f, 8.f, 8.f)
	[
		SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "HomeScreen.ComboButton.MenuButton")
		.ContentPadding(FMargin(4.f, 4.f))
		.OnClicked(this, &SHomeScreen::OnShowHomePageWhenNewAnnouncementOptionClicked)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.HeightOverride(16.f)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Check"))
					.Visibility_Lambda([this] ()
					{
						return bShowHomePageOption ? EVisibility::Visible : EVisibility::Hidden;
					})
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
				.WrapTextAt(222.f)
				.Text(LOCTEXT("HomeScreenShowHomePage", "Show Home page when new announcements are available"))
				.ColorAndOpacity_Lambda([this] ()
				{
					return bShowHomePageOption ? FStyleColors::White : FStyleColors::White25;
				})
			]
		]
	];
}

void SHomeScreen::CheckInternetConnection()
{
	// Fire another request only if the previous one finished
	if (HttpRetryRequest.IsValid())
	{
		return;
	}

	bIsRequestFinished = false;

	HttpRetryRequest = HttpRetryManager->CreateRequest(
		FHttpRetrySystem::FRetryLimitCountSetting(3),
		FHttpRetrySystem::FRetryTimeoutRelativeSecondsSetting(3),
		FHttpRetrySystem::FRetryResponseCodes(),
		FHttpRetrySystem::FRetryVerbs(),
		FHttpRetrySystem::FRetryDomainsPtr(),
		FHttpRetrySystem::FRetryLimitCountSetting(3),
		FHttpRetrySystem::FExponentialBackoffCurve());

	HttpRetryRequest->SetURL(TEXT("https://www.google.com/generate_204"));
	HttpRetryRequest->SetVerb("GET");

	HttpRetryRequest->OnProcessRequestComplete().BindLambda([this](FHttpRequestPtr Request, FHttpResponsePtr Response, bool bWasSuccessful)
		{
			bIsRequestFinished = true;
			bIsConnected = bWasSuccessful;
			HttpRetryRequest.Reset();
		});

	HttpRetryRequest->ProcessRequest();
}

bool SHomeScreen::IsConnectedToInternet() const
{
	return bIsConnected;
}

bool SHomeScreen::IsMainSectionEnabled(EMainSectionMenu InHomeSection) const
{
	return IsConnectedToInternet() || InHomeSection == EMainSectionMenu::Home;
}

int32 SHomeScreen::GetNoInternetIconIndex() const
{
	return bIsRequestFinished? 0 /** No Internet */ : 1 /** Retrying */;
}

void SHomeScreen::OnNavigateToSection(EMainSectionMenu InSectionToNavigate)
{
	OnMainHomeSectionChanged(ECheckBoxState::Checked, InSectionToNavigate);
}

FText SHomeScreen::GetAutoLoadProjectComboBoxLabelText() const
{
	return AutoLoadProjectComboBoxSelection == EAutoLoadProject::HomeScreen ? LOCTEXT("HomeScreenComboHomeTab", "Home Tab") : LOCTEXT("HomeScreenComboMostRecentProject", "Most Recent Project");
}

EVisibility SHomeScreen::GetAutoLoadProjectComboBoxContentIconVisibility(EAutoLoadProject InAutoLoadOption) const
{
	return AutoLoadProjectComboBoxSelection == InAutoLoadOption ? EVisibility::Visible : EVisibility::Hidden;
}

FReply SHomeScreen::OnInternetConnectionRetried()
{
	CheckInternetConnection();
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
