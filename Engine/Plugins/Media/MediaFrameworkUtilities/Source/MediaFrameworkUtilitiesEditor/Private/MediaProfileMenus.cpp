// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaFrameworkUtilitiesEditor/Public/MediaProfileMenus.h"

#include "AssetToolsModule.h"
#include "Editor.h"
#include "SMediaProfileSourceTexturePicker.h"
#include "AssetEditor/MediaProfileEditorUserSettings.h"
#include "Factories/MediaProfileFactoryNew.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/FeedbackContext.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfilePlaybackManager.h"
#include "Profile/MediaProfileSettings.h"
#include "Styling/SlateIconFinder.h"
#include "Styling/ToolBarStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UI/MediaFrameworkUtilitiesEditorStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"

#define LOCTEXT_NAMESPACE "MediaFrameworkUtilitiesMenus"

namespace UE::MediaFrameworkUtilities::Private
{
	class SMediaProfileToolBarButton : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SMediaProfileToolBarButton) {}
			SLATE_ARGUMENT(FText, ToolTipText)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			const FToolBarStyle& ToolbarStyle = FAppStyle::Get().GetWidgetStyle<FToolBarStyle>("SlimToolbar");

			SetToolTipText(InArgs._ToolTipText);

			ChildSlot
			[
				SNew(SHorizontalBox)
				
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Fill)
				[
					SNew(SBorder)
					.BorderImage(this, &SMediaProfileToolBarButton::GetButtonBorderImage)
					.Padding(0.0f)		
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SAssignNew(Button, SButton)
						.ContentPadding(0.f)
						.ButtonStyle(&ToolbarStyle.SettingsComboButton.ButtonStyle)
						.OnClicked(this, &SMediaProfileToolBarButton::OnButtonClicked)
						[
							SNew(SImage)
							.Image(FMediaFrameworkUtilitiesEditorStyle::Get().GetBrush(TEXT("ClassIcon.MediaProfile")))
							.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
						]
					]
				]
				
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Fill)
				[
					SNew(SBorder)
					.BorderImage(this, &SMediaProfileToolBarButton::GetDropdownBorderImage)
					.Padding(0.0f)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SAssignNew(Dropdown, SComboButton)
						.ContentPadding(0.f)
						.ComboButtonStyle(&ToolbarStyle.SettingsComboButton)
						.OnGetMenuContent_Static(&Menus::GenerateMediaProfileDropdownMenu)
					]
				]
			];
		}
		
	private:
		FReply OnButtonClicked()
		{
			Menus::OpenExistingOrCreateNewMediaProfile();
			return FReply::Handled();
		}
		
		const FSlateBrush* GetButtonBorderImage() const
		{
			if (Button->IsHovered())
			{
				return FAppStyle::Get().GetBrush("ToolbarSettingsRegion.LeftHover");
			}
			
			if (Dropdown->IsHovered())
			{
				return FAppStyle::Get().GetBrush("ToolbarSettingsRegion.Left");
			}
			
			return FStyleDefaults::GetNoBrush();
		}
		
		const FSlateBrush* GetDropdownBorderImage() const
		{
			if (Dropdown->IsHovered())
			{
				return FAppStyle::Get().GetBrush("ToolbarSettingsRegion.RightHover");
			}
			
			if (Button->IsHovered())
			{
				return FAppStyle::Get().GetBrush("ToolbarSettingsRegion.Right");
			}
			
			return FStyleDefaults::GetNoBrush();
		}
		
	private:
		TSharedPtr<SButton> Button;
		TSharedPtr<SComboButton> Dropdown;
	};
	
	void CreateNewMediaProfile()
	{
		UMediaProfileFactoryNew* FactoryInstance = DuplicateObject<UMediaProfileFactoryNew>(GetDefault<UMediaProfileFactoryNew>(), GetTransientPackage());
		UMediaProfile* NewAsset = Cast<UMediaProfile>(FAssetToolsModule::GetModule().Get().CreateAssetWithDialog(UMediaProfile::StaticClass(), FactoryInstance));
		if (NewAsset != nullptr)
		{
			GetMutableDefault<UMediaProfileEditorSettings>()->SetUserMediaProfile(NewAsset);
			IMediaProfileManager::Get().SetCurrentMediaProfile(NewAsset);
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(NewAsset);
		}
	}
	
	void SelectExistingMediaProfile(const FAssetData& AssetData)
	{
		FSlateApplication::Get().DismissAllMenus();

		GWarn->BeginSlowTask(LOCTEXT("MediaProfileLoadPackage", "Loading Media Profile"), true, false);
		UMediaProfile* Asset = Cast<UMediaProfile>(AssetData.GetAsset());
		GWarn->EndSlowTask();

		GetMutableDefault<UMediaProfileEditorSettings>()->SetUserMediaProfile(Asset);
		IMediaProfileManager::Get().SetCurrentMediaProfile(Asset);
	}
	
	void GenerateExistingMediaProfilesSubMenu(FMenuBuilder& MenuBuilder)
	{
		// The contents of this menu are added as a custom widget with its own search field so we
		// disable searching in this parent menu to avoid displaying two search fields to the user.
		MenuBuilder.SetSearchable(false);

		UMediaProfile* CurrentMediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
		FAssetData CurrentAssetData = CurrentMediaProfile ? FAssetData(CurrentMediaProfile) : FAssetData();

		TArray<const UClass*> ClassFilters;
		ClassFilters.Add(UMediaProfile::StaticClass());

		MenuBuilder.AddWidget(
			PropertyCustomizationHelpers::MakeAssetPickerWithMenu(
				CurrentAssetData,
				CurrentMediaProfile != nullptr,
				false,
				ClassFilters,
				TArray<UFactory*>(),
				FOnShouldFilterAsset::CreateLambda([CurrentAssetData](const FAssetData& InAssetData){ return InAssetData == CurrentAssetData; }),
				FOnAssetSelected::CreateStatic(&SelectExistingMediaProfile),
				FSimpleDelegate()
			),
			FText::GetEmpty(),
			true,
			false
		);
	}
	
	bool IsMediaCapturing(int32 InMediaOutputIndex)
	{
		UMediaProfile* CurrentMediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
		if (!CurrentMediaProfile)
		{
			return false;
		}
		
		return CurrentMediaProfile->GetPlaybackManager()->IsOutputCapturingFromIndex(InMediaOutputIndex);
	}
	
	void ToggleMediaCapture(int32 InMediaOutputIndex)
	{
		UMediaProfileEditorCaptureSettings* CaptureSettings = GetMutableDefault<UMediaProfileEditorCaptureSettings>();
		UMediaProfile* CurrentMediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
		if (!CaptureSettings || !CurrentMediaProfile)
		{
			return;
		}

		UMediaOutput* MediaOutput = CurrentMediaProfile->GetMediaOutput(InMediaOutputIndex);
		if (!MediaOutput)
		{
			return;
		}

		UMediaProfilePlaybackManager* PlaybackManager = CurrentMediaProfile->GetPlaybackManager();
		if (!PlaybackManager)
		{
			return;
		}

		using namespace UE::MediaFrameworkWorldSettings::Helpers;

		if (!PlaybackManager->IsOutputCapturing(MediaOutput))
		{
			if (FMediaFrameworkCaptureCurrentViewportOutputInfo* CurrentViewportOutputInfo =
				FindFirstOutputInfoForMediaOutput<FMediaFrameworkCaptureCurrentViewportOutputInfo>(CaptureSettings, MediaOutput))
			{
				PlaybackManager->OpenActiveViewportOutput(MediaOutput, CurrentViewportOutputInfo->CaptureOptions, CaptureSettings->bAutoRestartCaptureOnChange);
			}

			if (FMediaFrameworkCaptureCameraViewportCameraOutputInfo* ViewportCapture =
				FindFirstOutputInfoForMediaOutput<FMediaFrameworkCaptureCameraViewportCameraOutputInfo>(CaptureSettings, MediaOutput))
			{
				// Make sure there is a managed viewport before starting the capture
				TSharedPtr<FViewportClient> ViewportClient = PlaybackManager->GetOrCreateManagedViewport(MediaOutput, ViewportCapture->ViewMode);
				if (ViewportClient.IsValid())
				{
					PlaybackManager->OpenManagedViewportOutput(MediaOutput, ViewportCapture->CaptureOptions, CaptureSettings->bAutoRestartCaptureOnChange);
				}
			}

			if (FMediaFrameworkCaptureRenderTargetCameraOutputInfo* RenderTargetCapture =
				FindFirstOutputInfoForMediaOutput<FMediaFrameworkCaptureRenderTargetCameraOutputInfo>(CaptureSettings, MediaOutput))
			{
				PlaybackManager->OpenRenderTargetOutput(MediaOutput, RenderTargetCapture->RenderTarget, RenderTargetCapture->CaptureOptions, CaptureSettings->bAutoRestartCaptureOnChange);
			}

			if (FMediaFrameworkCaptureMediaTextureOutputInfo* MediaTextureCapture =
				FindFirstOutputInfoForMediaOutput<FMediaFrameworkCaptureMediaTextureOutputInfo>(CaptureSettings, MediaOutput))
			{
				// For media texture capture, if the media texture is from a media profile source, make sure the source is open before starting capture
				int32 MediaSourceIndex = INDEX_NONE;
				if (PlaybackManager->IsValidSourceMediaTexture(MediaTextureCapture->MediaTexture, MediaSourceIndex))
				{
					PlaybackManager->OpenSourceFromIndex(MediaSourceIndex, CurrentMediaProfile);
				}
				
				PlaybackManager->OpenMediaTextureOutput(MediaOutput, MediaTextureCapture->MediaTexture, MediaTextureCapture->CaptureOptions, MediaTextureCapture->Transform, CaptureSettings->bAutoRestartCaptureOnChange);
			}
		}
		else
		{
			PlaybackManager->CloseOutputFromIndex(InMediaOutputIndex);
		}
	}
	
	void AddMediaCaptureEntries(FMenuBuilder& MenuBuilder)
	{
		UMediaProfileEditorCaptureSettings* CaptureSettings = GetMutableDefault<UMediaProfileEditorCaptureSettings>();
		UMediaProfile* CurrentMediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
		if (!CaptureSettings || !CurrentMediaProfile)
		{
			return;
		}

		MenuBuilder.BeginSection("Capture", LOCTEXT("CaptureSection", "Capture"));
		{
			const int32 NumOutputs = CurrentMediaProfile->NumMediaOutputs();
			for (int32 Index = 0; Index < NumOutputs; ++Index)
			{
				if (UMediaOutput* MediaOutput = CurrentMediaProfile->GetMediaOutput(Index))
				{
					if (UE::MediaFrameworkWorldSettings::Helpers::HasAnyOutputInfoForMediaOutput(CaptureSettings, MediaOutput))
					{
						MenuBuilder.AddMenuEntry(
							FText::FromString(CurrentMediaProfile->GetLabelForMediaOutput(Index)),
							FText::GetEmpty(),
							FSlateIconFinder::FindIconForClass(MediaOutput->GetClass()),
							FUIAction(
								FExecuteAction::CreateStatic(&ToggleMediaCapture, Index),
								FCanExecuteAction(),
								FIsActionChecked::CreateStatic(&IsMediaCapturing, Index)),
							NAME_None,
							EUserInterfaceActionType::ToggleButton);
					}
				}
			}
		}
		MenuBuilder.EndSection();
	}
}

void UE::MediaFrameworkUtilities::Menus::OpenExistingOrCreateNewMediaProfile()
{
	if (UMediaProfile* MediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile())
	{
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(MediaProfile);
	}
	else
	{
		Private::CreateNewMediaProfile();
	}
}

TSharedRef<SWidget> UE::MediaFrameworkUtilities::Menus::GenerateMediaProfileDropdownMenu()
{
	const bool bShouldCloseWindowAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, nullptr);

	MenuBuilder.BeginSection("Profile", LOCTEXT("NewMediaProfileSection", "New"));
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CreateMenuLabel", "Create Media Profile"),
			LOCTEXT("CreateMenuTooltip", "Create a new Media Profile asset."),
			FSlateIcon(FMediaFrameworkUtilitiesEditorStyle::GetStyleSetName(), TEXT("ClassIcon.MediaProfile")),
			FUIAction(
				FExecuteAction::CreateStatic(&Private::CreateNewMediaProfile)
			)
		);
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("Profile", LOCTEXT("MediaProfileSection", "Media Profile"));
	{
		UMediaProfile* Profile = IMediaProfileManager::Get().GetCurrentMediaProfile();
		const bool bIsProfileValid = Profile != nullptr;

		MenuBuilder.AddSubMenu(
			TAttribute<FText>::CreateLambda([]
			{
				if (UMediaProfile* Profile = IMediaProfileManager::Get().GetCurrentMediaProfile())
				{
					return FText::FromName(Profile->GetFName());
				}
				
				return LOCTEXT("SelectMenuLabel", "Select a Media Profile");
			}),
			LOCTEXT("SelectMenuTooltip", "Select the current profile for this editor."),
			FNewMenuDelegate::CreateStatic(&Private::GenerateExistingMediaProfilesSubMenu),
			FUIAction(
				FExecuteAction(),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([]
				{
					return IMediaProfileManager::Get().GetCurrentMediaProfile() != nullptr;
				})
			),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);
	}
	MenuBuilder.EndSection();

	Private::AddMediaCaptureEntries(MenuBuilder);

	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> UE::MediaFrameworkUtilities::Menus::CreateMediaProfileToolBarButton(const FText& InToolTipText)
{
	return SNew(Private::SMediaProfileToolBarButton)
		.ToolTipText(InToolTipText);
}

#undef LOCTEXT_NAMESPACE
