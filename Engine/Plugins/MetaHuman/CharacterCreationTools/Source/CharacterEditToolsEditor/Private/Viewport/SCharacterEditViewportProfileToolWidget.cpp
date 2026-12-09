// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Viewport/SCharacterEditViewportProfileToolWidget.h"

#include "IDetailsView.h"
#include "HAL/PlatformTime.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "Tools/Viewport/CharacterEditViewportProfileTool.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCharacterEditViewportProfileToolWidget"

void SCharacterEditViewportProfileToolWidget::Construct(const FArguments& InArgs)
{
	Tool = InArgs._Tool;

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bShowScrollBar = false;
	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.bLockable = false;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda([](const FPropertyAndParent& InPropertyAndParent)
	{
		const FProperty& RootProperty = InPropertyAndParent.ParentProperties.IsEmpty()
			? InPropertyAndParent.Property
			: *InPropertyAndParent.ParentProperties.Last();
		return RootProperty.GetFName() == FName(TEXT("WorkingState"));
	}));
	RefreshProfileOptions();

	ChildSlot
	[
		SNew(SExpandableArea)
		.BorderImage(FAppStyle::Get().GetBrush("DetailsView.CategoryTop"))
		.BodyBorderImage(FAppStyle::Get().GetBrush("DetailsView.CategoryBottom"))
		.AreaTitle(LOCTEXT("ViewportTitle", "Viewport"))
		.AreaTitleFont(FAppStyle::Get().GetFontStyle("DetailsView.CategoryFontStyle"))
		.AreaTitlePadding(FMargin(4.0f, 2.0f))
		.HeaderPadding(FMargin(4.0f, 2.0f))
		.OnAreaExpansionChanged(this, &SCharacterEditViewportProfileToolWidget::HandleSectionExpansionChanged)
		.Padding(FMargin(6.0f, 2.0f))
		.Visibility(this, &SCharacterEditViewportProfileToolWidget::GetToolVisibility)
		.BodyContent()
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.Padding(2.0f)
				[
					SAssignNew(ProfileComboBox, SComboBox<TSharedPtr<FName>>)
					.Tag(FName(TEXT("ViewportProfile.Select")))
					.OptionsSource(&ProfileOptions)
					.IsEnabled(this, &SCharacterEditViewportProfileToolWidget::IsToolAvailable)
					.ToolTipText(LOCTEXT("SelectTooltip", "Select a viewport profile. Selection can be undone."))
					.OnComboBoxOpening(this, &SCharacterEditViewportProfileToolWidget::RefreshProfileOptions)
					.OnGenerateWidget(this, &SCharacterEditViewportProfileToolWidget::GenerateProfileOptionWidget)
					.OnSelectionChanged(this, &SCharacterEditViewportProfileToolWidget::SelectProfile)
					.Content()
					[
						SNew(STextBlock)
						.Tag(FName(TEXT("ViewportProfile.Selection")))
						.Text(this, &SCharacterEditViewportProfileToolWidget::GetActiveDisplayName)
						.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.0f)
				[
					SNew(SButton)
					.Tag(FName(TEXT("ViewportProfile.Add")))
					.Text(LOCTEXT("AddLabel", "Add Profile"))
					.IsEnabled(false)
					.ToolTipText(LOCTEXT("AddTooltip", "Adding viewport profiles is not available yet."))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.0f)
				[
					SNew(SButton)
					.Tag(FName(TEXT("ViewportProfile.Clone")))
					.Text(LOCTEXT("CloneLabel", "Clone Profile"))
					.IsEnabled(false)
					.ToolTipText(LOCTEXT("CloneTooltip", "Cloning viewport profiles is not available yet."))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.0f)
				[
					SNew(SButton)
					.Tag(FName(TEXT("ViewportProfile.Reset")))
					.Text(LOCTEXT("ResetLabel", "Reset to Default"))
					.IsEnabled(this, &SCharacterEditViewportProfileToolWidget::CanResetActiveProfile)
					.ToolTipText(LOCTEXT("ResetTooltip", "Restore the selected profile's authored viewport settings without changing the selection."))
					.OnClicked(this, &SCharacterEditViewportProfileToolWidget::HandleResetClicked)
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				DetailsView.ToSharedRef()
			]
		]
	];

	RefreshProfileOptions();
}

void SCharacterEditViewportProfileToolWidget::Tick(const FGeometry& AllottedGeometry, double InCurrentTime, float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	RefreshProfileOptions();
	UpdateCachedResetState(FPlatformTime::Seconds(), false);
}

SCharacterEditViewportProfileToolWidget::~SCharacterEditViewportProfileToolWidget()
{
	if (UCharacterEditViewportProfileTool* ProfileTool = ResolvedTool.Get())
	{
		if (ToolChangedHandle.IsValid())
		{
			ProfileTool->OnChanged.Remove(ToolChangedHandle);
		}
	}
}

void SCharacterEditViewportProfileToolWidget::ResolveTool()
{
	const TWeakObjectPtr<UCharacterEditViewportProfileTool> CurrentTool = Tool.Get(TWeakObjectPtr<UCharacterEditViewportProfileTool>());
	if (ResolvedTool == CurrentTool)
	{
		return;
	}

	if (UCharacterEditViewportProfileTool* PreviousTool = ResolvedTool.Get())
	{
		if (ToolChangedHandle.IsValid())
		{
			PreviousTool->OnChanged.Remove(ToolChangedHandle);
		}
	}
	ToolChangedHandle.Reset();
	ResolvedTool = CurrentTool;

	if (UCharacterEditViewportProfileTool* NewTool = ResolvedTool.Get())
	{
		ToolChangedHandle = NewTool->OnChanged.AddSP(this, &SCharacterEditViewportProfileToolWidget::HandleToolChanged);
	}
	UpdateCachedResetState(FPlatformTime::Seconds(), true);
}

void SCharacterEditViewportProfileToolWidget::HandleToolChanged(FConstStructView Payload)
{
	UpdateCachedResetState(FPlatformTime::Seconds(), false);
}

void SCharacterEditViewportProfileToolWidget::HandleSectionExpansionChanged(bool bIsExpanded)
{
	bIsSectionExpanded = bIsExpanded;
	if (bIsSectionExpanded)
	{
		UpdateCachedResetState(FPlatformTime::Seconds(), true);
	}
	else
	{
		bCachedCanResetActiveProfile = false;
	}
}

void SCharacterEditViewportProfileToolWidget::UpdateCachedResetState(double InCurrentTime, bool bForce)
{
	if (!bIsSectionExpanded)
	{
		bCachedCanResetActiveProfile = false;
		return;
	}

	UCharacterEditViewportProfileTool* ProfileTool = GetUsableTool();
	if (!ProfileTool || ProfileTool != ResolvedTool.Get())
	{
		bCachedCanResetActiveProfile = false;
		LastResetStateCheckTime = InCurrentTime;
		return;
	}

	constexpr double ResetStatePollIntervalSeconds = 0.1;
	if (bForce || InCurrentTime - LastResetStateCheckTime >= ResetStatePollIntervalSeconds)
	{
		bCachedCanResetActiveProfile = ProfileTool->HasViewportProfileChanges();
		LastResetStateCheckTime = InCurrentTime;
	}
}

UCharacterEditViewportProfileTool* SCharacterEditViewportProfileToolWidget::GetUsableTool() const
{
	// Read live availability so a collapsed widget can reappear.
	const TWeakObjectPtr<UCharacterEditViewportProfileTool> CurrentTool = Tool.Get(TWeakObjectPtr<UCharacterEditViewportProfileTool>());
	UCharacterEditViewportProfileTool* ProfileTool = CurrentTool.Get();
	return IsValid(ProfileTool) && ProfileTool->GetActiveProfile() && !ProfileTool->GetProfiles().IsEmpty()
		? ProfileTool : nullptr;
}

bool SCharacterEditViewportProfileToolWidget::IsToolAvailable() const
{
	return GetUsableTool() != nullptr;
}

bool SCharacterEditViewportProfileToolWidget::CanResetActiveProfile() const
{
	if (!bIsSectionExpanded || !bCachedCanResetActiveProfile)
	{
		return false;
	}

	const UCharacterEditViewportProfileTool* ProfileTool = GetUsableTool();
	return ProfileTool != nullptr && ProfileTool == ResolvedTool.Get();
}

EVisibility SCharacterEditViewportProfileToolWidget::GetToolVisibility() const
{
	return IsToolAvailable() ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SCharacterEditViewportProfileToolWidget::GetActiveDisplayName() const
{
	if (const UCharacterEditViewportProfileTool* ProfileTool = GetUsableTool())
	{
		return ProfileTool->GetActiveDisplayName();
	}
	return FText::GetEmpty();
}

void SCharacterEditViewportProfileToolWidget::RefreshProfileOptions()
{
	ResolveTool();
	UCharacterEditViewportProfileTool* ProfileTool = GetUsableTool();
	const TWeakObjectPtr<UCharacterEditViewportProfileTool> CurrentAvailableTool = ProfileTool;
	if (DetailsTool != CurrentAvailableTool)
	{
		DetailsTool = CurrentAvailableTool;
		DetailsView->SetObject(ProfileTool);
	}

	const TConstArrayView<FCharacterEditViewportProfile> Profiles = ProfileTool
		? ProfileTool->GetProfiles() : TConstArrayView<FCharacterEditViewportProfile>();
	bool bOptionsChanged = OptionsTool.Get() != ProfileTool || ProfileOptions.Num() != Profiles.Num();
	if (!bOptionsChanged)
	{
		for (int32 ProfileIndex = 0; ProfileIndex < Profiles.Num(); ++ProfileIndex)
		{
			if (*ProfileOptions[ProfileIndex] != Profiles[ProfileIndex].ProfileName)
			{
				bOptionsChanged = true;
				break;
			}
		}
	}

	if (bOptionsChanged)
	{
		OptionsTool = ProfileTool;
		ProfileOptions.Reset(Profiles.Num());
		for (const FCharacterEditViewportProfile& Profile : Profiles)
		{
			ProfileOptions.Add(MakeShared<FName>(Profile.ProfileName));
		}
		if (ProfileComboBox.IsValid())
		{
			ProfileComboBox->RefreshOptions();
		}
	}

	if (ProfileComboBox.IsValid())
	{
		const FName ActiveProfileName = ProfileTool ? ProfileTool->GetActiveProfileName() : NAME_None;
		const TSharedPtr<FName>* ActiveOption = ProfileOptions.FindByPredicate([ActiveProfileName](const TSharedPtr<FName>& Option)
		{
			return *Option == ActiveProfileName;
		});
		const TSharedPtr<FName> SelectedOption = ActiveOption ? *ActiveOption : nullptr;
		if (ProfileComboBox->GetSelectedItem() != SelectedOption)
		{
			ProfileComboBox->SetSelectedItem(SelectedOption);
		}
	}
}

TSharedRef<SWidget> SCharacterEditViewportProfileToolWidget::GenerateProfileOptionWidget(TSharedPtr<FName> InProfileName)
{
	check(InProfileName.IsValid());
	return SNew(STextBlock)
		.Text(this, &SCharacterEditViewportProfileToolWidget::GetProfileDisplayName, *InProfileName)
		.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")));
}

FText SCharacterEditViewportProfileToolWidget::GetProfileDisplayName(FName InProfileName) const
{
	if (const UCharacterEditViewportProfileTool* ProfileTool = GetUsableTool())
	{
		if (const FCharacterEditViewportProfile* Profile = ProfileTool->GetConfig()->FindProfileByName(InProfileName))
		{
			return Profile->DisplayName.IsEmpty() ? FText::FromName(InProfileName) : Profile->DisplayName;
		}
	}
	return FText::GetEmpty();
}

void SCharacterEditViewportProfileToolWidget::SelectProfile(TSharedPtr<FName> InProfileName, ESelectInfo::Type InSelectInfo)
{
	if (InSelectInfo != ESelectInfo::Direct && InProfileName.IsValid())
	{
		if (UCharacterEditViewportProfileTool* ProfileTool = GetUsableTool())
		{
			ProfileTool->SetActiveProfile(*InProfileName);
			UpdateCachedResetState(FPlatformTime::Seconds(), true);
		}
	}
}

FReply SCharacterEditViewportProfileToolWidget::HandleResetClicked()
{
	if (bIsSectionExpanded)
	{
		if (UCharacterEditViewportProfileTool* ProfileTool = GetUsableTool())
		{
			// The attribute uses a cached value, but the action always validates current native state.
			if (ProfileTool->HasViewportProfileChanges())
			{
				ProfileTool->RefreshViewport();
			}
			UpdateCachedResetState(FPlatformTime::Seconds(), true);
		}
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
