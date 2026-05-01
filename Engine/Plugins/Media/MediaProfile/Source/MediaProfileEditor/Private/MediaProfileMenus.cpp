// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaProfileEditor/Public/MediaProfileMenus.h"

#include "AssetToolsModule.h"
#include "Editor.h"
#include "IMediaProfileEditorModule.h"
#include "SMediaProfileSourceTexturePicker.h"
#include "Factories/MediaProfileFactoryNew.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/FeedbackContext.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfileSettings.h"
#include "Styling/ToolBarStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UI/MediaProfileEditorStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"

#define LOCTEXT_NAMESPACE "MediaProfileMenus"

namespace UE::MediaProfile::Private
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
							.Image(FMediaProfileEditorStyle::Get().GetBrush(TEXT("ClassIcon.MediaProfile")))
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
}

void UE::MediaProfile::Menus::OpenExistingOrCreateNewMediaProfile()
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

TSharedRef<SWidget> UE::MediaProfile::Menus::GenerateMediaProfileDropdownMenu()
{
	const bool bShouldCloseWindowAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, nullptr, IMediaProfileEditorModule::Get().GetMediaProfileMenuExtender());

	MenuBuilder.BeginSection("NewMediaProfile", LOCTEXT("NewMediaProfileSection", "New"));
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CreateMenuLabel", "Create Media Profile"),
			LOCTEXT("CreateMenuTooltip", "Create a new Media Profile asset."),
			FSlateIcon(FMediaProfileEditorStyle::Get().GetStyleSetName(), TEXT("ClassIcon.MediaProfile")),
			FUIAction(
				FExecuteAction::CreateStatic(&Private::CreateNewMediaProfile)
			)
		);
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("MediaProfile", LOCTEXT("MediaProfileSection", "Media Profile"));
	{
		UMediaProfile* Profile = IMediaProfileManager::Get().GetCurrentMediaProfile();
	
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

	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> UE::MediaProfile::Menus::CreateMediaProfileToolBarButton(const FText& InToolTipText)
{
	return SNew(Private::SMediaProfileToolBarButton)
		.ToolTipText(InToolTipText);
}

#undef LOCTEXT_NAMESPACE
