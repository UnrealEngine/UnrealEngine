// Copyright Epic Games, Inc. All Rights Reserved.

#include "UI/MediaProfileMenuEntry.h"

#include "AssetEditor/MediaProfileCommands.h"
#include "AssetToolsModule.h"
#include "ClassViewerFilter.h"
#include "Editor.h"
#include "Factories/MediaProfileFactoryNew.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "IAssetTools.h"
#include "MediaOutput.h"
#include "Kismet2/SClassPickerDialog.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FeedbackContext.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfileSettings.h"
#include "PropertyCustomizationHelpers.h"
#include "ToolMenu.h"
#include "ToolMenuEntry.h"
#include "ToolMenuSection.h"
#include "ToolMenus.h"
#include "AssetEditor/MediaProfileEditorUserSettings.h"
#include "Profile/MediaProfilePlaybackManager.h"
#include "Styling/SlateIconFinder.h"

#include "Subsystems/AssetEditorSubsystem.h"

#define LOCTEXT_NAMESPACE "MediaProfileEditor"

namespace UE::MediaProfileMenuEntry::Private
{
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
}

struct FMediaProfileMenuEntryImpl
{
	FMediaProfileMenuEntryImpl()
	{
		TSharedPtr<FUICommandList> Actions = MakeShared<FUICommandList>();

		// Action to edit the current selected media profile
		Actions->MapAction(FMediaProfileCommands::Get().Edit,
			FExecuteAction::CreateLambda([this]()
			{
				if (UMediaProfile* MediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile())
				{
					GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(MediaProfile);
				}
				else
				{
					CreateNewProfile();
				}
			})
		);


		FString ButtonAlignmentString;

		/** 
		 * These settings aren't meant to be user-configurable, they're meant to allow an application (Currently LiveLinkHub)
		 * to provide an override to the default location and alignment of the widget. This ultimately allows hosting the MediaProfile toolbar button
		 * in a different asset editor than the Level Editor.
		 */
		GConfig->GetString(TEXT("MediaProfile"), TEXT("ButtonMenu"), ToolbarMenu, GEngineIni);
		GConfig->GetString(TEXT("MediaProfile"), TEXT("ButtonAlignment"), ButtonAlignmentString, GEngineIni);

		if (ToolbarMenu.IsEmpty())
		{
			ToolbarMenu = TEXT("LevelEditor.LevelEditorToolBar.User");
		}

		EToolMenuSectionAlign ButtonAlignment = EToolMenuSectionAlign::Default;
		if (!ButtonAlignmentString.IsEmpty())
		{
			ButtonAlignment = static_cast<EToolMenuSectionAlign>(StaticEnum<EToolMenuSectionAlign>()->GetValueByName(*ButtonAlignmentString));
		}

		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(*ToolbarMenu);
		FToolMenuSection& Section = Menu->FindOrAddSection("MediaProfile");
		Section.Alignment = ButtonAlignment;

		auto ButtonTooltipLambda = [this]() -> FText
		{
			UMediaProfile* MediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
			if (MediaProfile == nullptr)
			{
				return LOCTEXT("EmptyMediaProfile_ToolTip", "Create a new media profile");
			}
			return FText::Format(LOCTEXT("MediaProfile_ToolTip", "Edit '{0}'")
				, FText::FromName(MediaProfile->GetFName()));
		};

		// Add a button to edit the current media profile
		FToolMenuEntry MediaProfileButtonEntry = FToolMenuEntry::InitToolBarButton(
			FMediaProfileCommands::Get().Edit,
			LOCTEXT("MediaProfile_Label", "Media Profile"),
			MakeAttributeLambda(ButtonTooltipLambda),
			FSlateIcon(FMediaFrameworkUtilitiesEditorStyle::GetStyleSetName(), TEXT("ToolbarIcon.Edit"))
		);
		MediaProfileButtonEntry.SetCommandList(Actions);
		MediaProfileButtonEntry.ToolBarData.LabelOverride = FText::GetEmpty();

		FToolMenuEntry MediaProfileMenuEntry = FToolMenuEntry::InitComboButton(
		"MediaProfileMenu",
		FUIAction(),
		FOnGetContent::CreateRaw(this, &FMediaProfileMenuEntryImpl::GenerateMenuContent),
		LOCTEXT("LevelEditorToolbarMediaProfileButtonLabel", "MediaProfile"),
		LOCTEXT("LevelEditorToolbarMediaProfileButtonTooltip", "Configure current MediaProfile"),
		FSlateIcon(),
		true //bInSimpleComboBox
		);

		MediaProfileMenuEntry.StyleNameOverride = "CalloutToolbar";
		Section.AddEntry(MediaProfileButtonEntry);
		Section.AddEntry(MediaProfileMenuEntry);
	}

	~FMediaProfileMenuEntryImpl()
	{
		if (!IsEngineExitRequested() && UObjectInitialized())
		{
			UToolMenus::Get()->RemoveSection(*ToolbarMenu, "MediaProfile");
		}
	}

	UMediaProfile* GetCurrentProfile()
	{
		return IMediaProfileManager::Get().GetCurrentMediaProfile();
	}

	void CreateNewProfile()
	{
		UMediaProfileFactoryNew* FactoryInstance = DuplicateObject<UMediaProfileFactoryNew>(GetDefault<UMediaProfileFactoryNew>(), GetTransientPackage());
		FAssetToolsModule& AssetToolsModule = FAssetToolsModule::GetModule();
		UMediaProfile* NewAsset = Cast<UMediaProfile>(FAssetToolsModule::GetModule().Get().CreateAssetWithDialog(UMediaProfile::StaticClass(), FactoryInstance));
		if (NewAsset != nullptr)
		{
			GetMutableDefault<UMediaProfileEditorSettings>()->SetUserMediaProfile(NewAsset);
			IMediaProfileManager::Get().SetCurrentMediaProfile(NewAsset);
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(NewAsset);
		}
	}

	void NewProfileSelected(const FAssetData& AssetData)
	{
		FSlateApplication::Get().DismissAllMenus();

		GWarn->BeginSlowTask(LOCTEXT("MediaProfileLoadPackage", "Loading Media Profile"), true, false);
		UMediaProfile* Asset = Cast<UMediaProfile>(AssetData.GetAsset());
		GWarn->EndSlowTask();

		GetMutableDefault<UMediaProfileEditorSettings>()->SetUserMediaProfile(Asset);
		IMediaProfileManager::Get().SetCurrentMediaProfile(Asset);
	}

	TSharedRef<SWidget> GenerateMenuContent()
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
					FExecuteAction::CreateRaw(this, &FMediaProfileMenuEntryImpl::CreateNewProfile)
				)
			);
		}
		MenuBuilder.EndSection();

		MenuBuilder.BeginSection("Profile", LOCTEXT("MediaProfileSection", "Media Profile"));
		{
			UMediaProfile* Profile = GetCurrentProfile();
			const bool bIsProfileValid = Profile != nullptr;

			MenuBuilder.AddSubMenu(
				bIsProfileValid ? FText::FromName(Profile->GetFName()) : LOCTEXT("SelectMenuLabel", "Select a Media Profile"),
				LOCTEXT("SelectMenuTooltip", "Select the current profile for this editor."),
				FNewMenuDelegate::CreateRaw(this, &FMediaProfileMenuEntryImpl::AddObjectSubMenu),
				FUIAction(),
				NAME_None,
				EUserInterfaceActionType::RadioButton
			);
		}
		MenuBuilder.EndSection();

		AddCaptureEntries(MenuBuilder);

		return MenuBuilder.MakeWidget();
	}

	void AddObjectSubMenu(FMenuBuilder& MenuBuilder)
	{
		// The contents of this menu are added as a custom widget with its own search field so we
		// disable searching in this parent menu to avoid displaying two search fields to the user.
		MenuBuilder.SetSearchable(false);

		UMediaProfile* CurrentMediaProfile = GetCurrentProfile();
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
				FOnAssetSelected::CreateRaw(this, &FMediaProfileMenuEntryImpl::NewProfileSelected),
				FSimpleDelegate()
			),
			FText::GetEmpty(),
			true,
			false
		);
	}
	
	void AddCaptureEntries(FMenuBuilder& MenuBuilder)
	{
		UMediaProfileEditorCaptureSettings* CaptureSettings = GetMutableDefault<UMediaProfileEditorCaptureSettings>();
		UMediaProfile* CurrentMediaProfile = GetCurrentProfile();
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
								FExecuteAction::CreateStatic(&UE::MediaProfileMenuEntry::Private::ToggleMediaCapture, Index),
								FCanExecuteAction(),
								FIsActionChecked::CreateStatic(&UE::MediaProfileMenuEntry::Private::IsMediaCapturing, Index)),
							NAME_None,
							EUserInterfaceActionType::ToggleButton);
					}
				}
			}
		}
		MenuBuilder.EndSection();
	}

public:
	/** Path of the toolbar that should host the MediaProfile toolbar button. If unspecified by the config, it will default to the Level Editor's toolbar. */
	FString ToolbarMenu;
	static TUniquePtr<FMediaProfileMenuEntryImpl> Implementation;
};

TUniquePtr<FMediaProfileMenuEntryImpl> FMediaProfileMenuEntryImpl::Implementation;

void FMediaProfileMenuEntry::Register()
{
	if (!IsRunningCommandlet() && GetDefault<UMediaProfileEditorSettings>()->bDisplayInToolbar)
	{
		FMediaProfileMenuEntryImpl::Implementation = MakeUnique<FMediaProfileMenuEntryImpl>();
	}
}

void FMediaProfileMenuEntry::Unregister()
{
	FMediaProfileMenuEntryImpl::Implementation.Reset();
}

#undef LOCTEXT_NAMESPACE
