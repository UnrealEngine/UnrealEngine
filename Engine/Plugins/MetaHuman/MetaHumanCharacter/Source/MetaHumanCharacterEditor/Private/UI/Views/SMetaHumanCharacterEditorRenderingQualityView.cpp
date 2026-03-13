// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorRenderingQualityView.h"

#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Input/SButton.h"

#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorRenderingQualitySettings.h"
#include "UI/Widgets/SMetaHumanCharacterEditorTextComboBox.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorRenderingQualityView"

void SMetaHumanCharacterEditorRenderingQualityView::Construct(const FArguments& InArgs, const int32 InActiveProfileIndex)
{
	OnRenderingQualityProfileUpdate = InArgs._OnRenderingQualityProfileUpdate;

	CreateSettingsView();
	RebuildProfileNames();
	SwitchToProfile(InActiveProfileIndex, /* bBroadcastSwitch */ false);

	this->ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.Padding(2.0f, 1.0f, 2.0f, 1.0f)
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.Padding(2.0f)
			[
				SAssignNew(ProfileComboBox, SMetaHumanCharacterEditorTextComboBox, ProfileNames, ProfileNames.IsValidIndex(Proxy->ActiveProfileIndex) ? ProfileNames[Proxy->ActiveProfileIndex] : nullptr)
				.ToolTipText(LOCTEXT("RenderingQualityProfileComboBoxToolTip", "Allows for switching between scene environment and lighting profiles."))
				.OnSelectionChanged(this, &SMetaHumanCharacterEditorRenderingQualityView::SwitchToProfile)
				.IsEnabled_Lambda([this]() -> bool
				{
					return !ProfileNames.IsEmpty();
				})
			]
			+ SHorizontalBox::Slot()
			.Padding(2.0f)
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("AddProfileButton", "Add Profile"))
				.ToolTipText(LOCTEXT("RenderingQualityProfileAddProfile", "Adds a new profile."))
				.OnClicked(this, &SMetaHumanCharacterEditorRenderingQualityView::OnAddProfileClicked)
			]
			+ SHorizontalBox::Slot()
			.Padding(2.0f)
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("CloneProfileButton", "Clone Profile"))
				.ToolTipText(LOCTEXT("RenderingQualityProfileCloneProfile", "Clones this profile into a new profile."))
				.OnClicked(this, &SMetaHumanCharacterEditorRenderingQualityView::OnCloneProfileClicked)
			]
			+ SHorizontalBox::Slot()
			.Padding(2.0f)
			.AutoWidth()
			[
				SNew(SButton)
				.Text_Lambda([this]()
				{
					if (Proxy->RenderingQualityProfile.bMetaHumanCharacterDefault)
					{
						return LOCTEXT("ResetProfileButton", "Reset Profile");
					}
					return LOCTEXT("RemoveProfileButton", "Remove Profile");
				})
				.ToolTipText_Lambda([this]()
				{
					if (Proxy->RenderingQualityProfile.bMetaHumanCharacterDefault)
					{
						return LOCTEXT("RenderingQualityProfileResetProfile", "Resets the currently selected profile.");
					}
					return LOCTEXT("RenderingQualityProfileRemoveProfile", "Removes the currently selected profile.");
				})
				.IsEnabled_Lambda([this]()->bool
				{
					// There should more than one profile to delete a profile
					return ProfileNames.Num() > 1 || Proxy->RenderingQualityProfile.bMetaHumanCharacterDefault;
				})
				.OnClicked(this, &SMetaHumanCharacterEditorRenderingQualityView::OnRemoveOrResetProfileClicked)
			]
		]
		+ SVerticalBox::Slot()
		.Padding(2.0f, 1.0f, 2.0f, 1.0f)
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			[
				SettingsView->AsShared()
			]
		]
	];

	if (!Proxy->OnProfileNameUpdated.IsBoundToObject(this))
	{
		Proxy->OnProfileNameUpdated.AddSPLambda(this, [this]()
		{
			RebuildProfileNames();
			ProfileComboBox->SetOptions(ProfileNames);
			SetSelectedItem(Proxy->ActiveProfileIndex);
		});
	}
	if (!Proxy->OnProfileUpdated.IsBoundToObject(this))
	{
		Proxy->OnProfileUpdated.AddSPLambda(this, [this]()
		{
			OnRenderingQualityProfileUpdate.ExecuteIfBound(Proxy->ActiveProfileIndex);
		});
	}
}

void SMetaHumanCharacterEditorRenderingQualityView::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(Proxy);
}

FString SMetaHumanCharacterEditorRenderingQualityView::GetReferencerName() const
{
	return TEXT("MetaHumanCharacterEditorRenderingQualityView");
}

void SMetaHumanCharacterEditorRenderingQualityView::SetSelectedItem(const int32 InIndex) const
{
	ProfileComboBox->SetSelectedItem(InIndex);
}

void SMetaHumanCharacterEditorRenderingQualityView::CreateSettingsView()
{
	Proxy = NewObject<UMetaHumanCharacterRenderingQualityProfileProxy>();

	// Create a property view
	FPropertyEditorModule& EditModule = FModuleManager::Get().GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.DefaultsOnlyVisibility = EEditDefaultsOnlyNodeVisibility::Automatic;
	DetailsViewArgs.bShowOptions = false;
	DetailsViewArgs.bAllowMultipleTopLevelObjects = true;

	SettingsView = EditModule.CreateDetailView(DetailsViewArgs);

	SettingsView->SetObject(Proxy);
}

void SMetaHumanCharacterEditorRenderingQualityView::RebuildProfileNames()
{
	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);
	ProfileNames.Empty();
	for (const FMetaHumanCharacterRenderingQualityProfile& RenderingQualityProfile: Settings->GetAllRenderingQualityProfiles())
	{
		ProfileNames.Add(MakeShared<FString>(RenderingQualityProfile.ProfileName));
	}
}

void SMetaHumanCharacterEditorRenderingQualityView::SwitchToProfile(const int32 InIndex) const
{
	SwitchToProfile(InIndex, /* bBroadcastSwitch */ true);
}

void SMetaHumanCharacterEditorRenderingQualityView::SwitchToProfile(const int32 InIndex, const bool bBroadcastSwitch) const
{
	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);
	if (Settings->IsValidRenderingQualityProfileIndex(InIndex))
	{
		Proxy->ActiveProfileIndex = InIndex;
		Proxy->SetActiveProfile(Settings->GetRenderingQualityProfile(InIndex));
		SettingsView->ForceRefresh();
		if (bBroadcastSwitch)
		{
			OnRenderingQualityProfileUpdate.ExecuteIfBound(Proxy->ActiveProfileIndex);
		}
	}
}

FReply SMetaHumanCharacterEditorRenderingQualityView::OnAddProfileClicked()
{
	FMetaHumanCharacterRenderingQualityProfile RenderingQualityProfile (TEXT("NewProfile"));
	CreateAndSelectNewProfile(RenderingQualityProfile);

	return FReply::Handled();
}

FReply SMetaHumanCharacterEditorRenderingQualityView::OnCloneProfileClicked()
{
	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);
	if (Settings->IsValidRenderingQualityProfileIndex(Proxy->ActiveProfileIndex))
	{
		FMetaHumanCharacterRenderingQualityProfile RenderingQualityProfile = Settings->GetRenderingQualityProfile(Proxy->ActiveProfileIndex);
		RenderingQualityProfile.ProfileName += TEXT("_Clone");
		RenderingQualityProfile.bMetaHumanCharacterDefault = false;
		CreateAndSelectNewProfile(RenderingQualityProfile);
	}
	return FReply::Handled();
}

FReply SMetaHumanCharacterEditorRenderingQualityView::OnRemoveOrResetProfileClicked()
{
	UMetaHumanCharacterEditorSettings* Settings = GetMutableDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);

	if (Proxy->RenderingQualityProfile.bMetaHumanCharacterDefault)
	{
		if (Proxy->RenderingQualityProfile.ProfileName == FMetaHumanCharacterRenderingQualityProfile::Epic.ProfileName)
		{
			Settings->SetRenderingQualityProfile(Proxy->ActiveProfileIndex, FMetaHumanCharacterRenderingQualityProfile::Epic);
		}
		else if (Proxy->RenderingQualityProfile.ProfileName == FMetaHumanCharacterRenderingQualityProfile::High.ProfileName)
		{
			Settings->SetRenderingQualityProfile(Proxy->ActiveProfileIndex, FMetaHumanCharacterRenderingQualityProfile::High);
		}
		else if (Proxy->RenderingQualityProfile.ProfileName == FMetaHumanCharacterRenderingQualityProfile::Medium.ProfileName)
		{
			Settings->SetRenderingQualityProfile(Proxy->ActiveProfileIndex, FMetaHumanCharacterRenderingQualityProfile::Medium);
		}

		Settings->SaveConfig();
		SwitchToProfile(Proxy->ActiveProfileIndex);
	}
	else
	{
		const int32 UserProfileIndex = Settings->GetUserRenderingQualityProfileIndex(Proxy->ActiveProfileIndex);
		Settings->RemoveUserRenderingQualityProfile(UserProfileIndex);

		Settings->SaveConfig();

		RebuildProfileNames();
		ProfileComboBox->SetOptions(ProfileNames);

		if (!ProfileNames.IsEmpty())
		{
			SetSelectedItem(0);
		}
	}

	return FReply::Handled();
}

void SMetaHumanCharacterEditorRenderingQualityView::CreateAndSelectNewProfile(FMetaHumanCharacterRenderingQualityProfile& InRenderingQuality)
{
	UMetaHumanCharacterEditorSettings* Settings = GetMutableDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);
	
	const TArray<FMetaHumanCharacterRenderingQualityProfile> AllProfiles = Settings->GetAllRenderingQualityProfiles();
	const FString UniqueProfileName = UMetaHumanCharacterEditorSettings::MakeUniqueKey(
		InRenderingQuality.ProfileName,
		[&AllProfiles](const FString& Key)
		{
			return AllProfiles.ContainsByPredicate([&Key](const FMetaHumanCharacterRenderingQualityProfile& RenderingQualityProfile)
			{
				return RenderingQualityProfile.ProfileName == Key;
			});
		}
	);

	InRenderingQuality.ProfileName = UniqueProfileName;
	Settings->AddUserRenderingQualityProfile(InRenderingQuality);
	Settings->SaveConfig();

	RebuildProfileNames();
	ProfileComboBox->SetOptions(ProfileNames);

	SetSelectedItem(Settings->GetAllRenderingQualityProfilesNum() - 1);
}

#undef LOCTEXT_NAMESPACE
