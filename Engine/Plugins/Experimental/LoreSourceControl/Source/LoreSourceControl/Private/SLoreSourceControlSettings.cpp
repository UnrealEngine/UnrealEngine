// Copyright Epic Games, Inc. All Rights Reserved.

#include "SLoreSourceControlSettings.h"
#include "LoreSourceControlModule.h"
#include "LoreSourceControlCVars.h"
#include "Modules/ModuleManager.h"
#include "Settings/EditorLoadingSavingSettings.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "EngineAnalytics.h"

#define LOCTEXT_NAMESPACE "SLoreSourceControlSettings"

void SLoreSourceControlSettings::Construct(const FArguments& InArgs)
{
	FSlateFontInfo Font = FAppStyle::GetFontStyle(TEXT("SourceControl.LoginWindow.Font"));

	ChildSlot
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.FillWidth(2.0f)
		.Padding(FMargin(0.0f, 0.0f, 16.0f, 0.0f))
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Right)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AutoCheckout", "Automatically check out files on edit"))
				.ToolTipText(GetAutoCheckOutDescription())
				.Font(Font)
			]
			+SVerticalBox::Slot()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Right)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AutoUndo", "Automatically undo operations on failed check out"))
				.ToolTipText(GetAutoUndoDescription())
				.Font(Font)
			]
			+SVerticalBox::Slot()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Right)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AutoBackup", "Automatically backup changes with each save"))
				.ToolTipText(GetAutoBackupDescription())
				.Font(Font)
			]
			+SVerticalBox::Slot()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Right)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AutoBackupOnExternalSave", "Automatically backup changes on external edits"))
				.ToolTipText(GetAutoBackupOnExternalSaveDescription())
				.Font(Font)
			]
		#if !UE_BUILD_SHIPPING
			+SVerticalBox::Slot()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Right)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("BackendServerOverride", "Environment variable backend override"))
				.ToolTipText(GetBackendServerOverrideDescription())
				.Font(Font)
			]
		#endif
		]
		+SHorizontalBox::Slot()
		.FillWidth(3.0f)
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			[
				SNew(SCheckBox)
				.IsEnabled(this, &SLoreSourceControlSettings::IsAutoCheckOutTogglable)
				.IsChecked(this, &SLoreSourceControlSettings::IsAutoCheckOutChecked)
				.OnCheckStateChanged(this, &SLoreSourceControlSettings::OnAutoCheckOutChanged)
				.ToolTipText_Raw(this, &SLoreSourceControlSettings::GetAutoCheckOutCheckBoxToolTipText)
			]
			+SVerticalBox::Slot()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			[
				SNew(SCheckBox)
				.IsEnabled(this, &SLoreSourceControlSettings::IsAutoUndoTogglable)
				.IsChecked(this, &SLoreSourceControlSettings::IsAutoUndoChecked)
				.OnCheckStateChanged(this, &SLoreSourceControlSettings::OnAutoUndoChanged)
				.ToolTipText_Raw(this, &SLoreSourceControlSettings::GetAutoUndoCheckBoxToolTipText)
			]
			+SVerticalBox::Slot()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			[
				SNew(SCheckBox)
				.IsEnabled(this, &SLoreSourceControlSettings::IsAutoBackupTogglable)
				.IsChecked(this, &SLoreSourceControlSettings::IsAutoBackupChecked)
				.OnCheckStateChanged(this, &SLoreSourceControlSettings::OnAutoBackupChanged)
				.ToolTipText_Raw(this, &SLoreSourceControlSettings::GetAutoBackupCheckBoxToolTipText)
			]
			+SVerticalBox::Slot()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			[
				SNew(SCheckBox)
				.IsEnabled(this, &SLoreSourceControlSettings::IsAutoBackupOnExternalSaveTogglable)
				.IsChecked(this, &SLoreSourceControlSettings::IsAutoBackupOnExternalSaveChecked)
				.OnCheckStateChanged(this, &SLoreSourceControlSettings::OnAutoBackupOnExternalSaveChanged)
				.ToolTipText_Raw(this, &SLoreSourceControlSettings::GetAutoBackupOnExternalSaveCheckBoxToolTipText)
			]
		#if !UE_BUILD_SHIPPING
			+SVerticalBox::Slot()
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 10.0f))
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Fill)
			[
				SNew(SEditableTextBox)
				.Text(FText::FromString(FLoreSourceControlModule::Get().GetBackendServerOverride()))
				.IsReadOnly(true)
				.ToolTipText(GetBackendServerOverrideDescription())
				.Font(Font)
			]
		#endif
		]
	];
}

bool SLoreSourceControlSettings::IsAutoCheckOutTogglable() const
{
	return !IsRewound();
}

ECheckBoxState SLoreSourceControlSettings::IsAutoCheckOutChecked() const
{
	const UEditorLoadingSavingSettings* LoadingSavingSettings = GetDefault<UEditorLoadingSavingSettings>();
	const bool bAutoCheckoutEnabled = LoadingSavingSettings->GetAutomaticallyCheckoutOnAssetModification();

	return (bAutoCheckoutEnabled) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SLoreSourceControlSettings::OnAutoCheckOutChanged(ECheckBoxState InValue)
{
	// We need to save the overridden auto-checkout state for Valkyrie only.
	// We can't save the value directly as we can't add a dependency on the ValkyrieEditor module,
	// so we raise an event.
	const bool bAutoCheckoutEnabled = InValue == ECheckBoxState::Checked;
	OnAutoCheckOutChanged(bAutoCheckoutEnabled);

	// If the user disables auto-checkout in the Lore preferences, automatically disable auto-undo
	// Otherwise, the value in the Valkyrie Editor Settings will still show up as checked.
	const bool bAutoUndoEnabled = FLoreSourceControlModule::Get().GetAutoUndoOnFailedCheckout();
	if (!bAutoCheckoutEnabled && bAutoUndoEnabled)
	{
		OnAutoUndoChanged(/*bEnabled=*/false);
	}

	// If the user enables auto-checkout in the Lore preferences, automatically enable auto-undo
	// The user can then disable it explicitly if desired.
	if (bAutoCheckoutEnabled && !bAutoUndoEnabled)
	{
		OnAutoUndoChanged(/*bEnabled=*/true);
	}
}

FText SLoreSourceControlSettings::GetAutoCheckOutCheckBoxToolTipText() const
{
	return IsRewound() ? LOCTEXT("AutoCheckOutDisabled_ToolTip", "This setting does not apply and cannot be changed while in a rewound state.") : GetAutoCheckOutDescription();
}

FText SLoreSourceControlSettings::GetAutoCheckOutDescription()
{
	return LOCTEXT("AutoCheckOut_Tooltip", "Automatically check out files on edit.");
}

void SLoreSourceControlSettings::OnAutoCheckOutChanged(bool bEnabled)
{
	FLoreSourceControlModule::Get()
		.OnConfigurationSettingChanged()
		.Broadcast(FName(TEXT("bAutomaticallyCheckoutOnAssetModificationValkyrieOverride")), bEnabled);

	if (UEditorLoadingSavingSettings* EditorLoadingSavingSettings = GetMutableDefault<UEditorLoadingSavingSettings>())
	{
		EditorLoadingSavingSettings->SetAutomaticallyCheckoutOnAssetModificationOverride(bEnabled);
	}

	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(
			TEXT("Editor.Usage.SourceControl.Settings"),
			TEXT("AutoCheckOut"),
			bEnabled ? TEXT("True") : TEXT("False")
		);
	}
}

bool SLoreSourceControlSettings::IsAutoUndoTogglable() const
{
	return !IsRewound() && (IsAutoCheckOutChecked() == ECheckBoxState::Checked);
}

ECheckBoxState SLoreSourceControlSettings::IsAutoUndoChecked() const
{
	const UEditorLoadingSavingSettings* LoadingSavingSettings = GetDefault<UEditorLoadingSavingSettings>();
	const bool bAutoCheckoutEnabled = LoadingSavingSettings->GetAutomaticallyCheckoutOnAssetModification();
	const bool bAutoUndoEnabled = FLoreSourceControlModule::Get().GetAutoUndoOnFailedCheckout();

	return (bAutoCheckoutEnabled && bAutoUndoEnabled) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SLoreSourceControlSettings::OnAutoUndoChanged(ECheckBoxState InValue)
{
	// We should only be able to toggle this if auto checkout is enabled.

	// We can't save the AutoUndo value directly as we can't add a dependency on the ValkyrieEditor module,
	// so we raise an event.
	const bool bAutoUndoEnabled = InValue == ECheckBoxState::Checked;
	OnAutoUndoChanged(bAutoUndoEnabled);
}

void SLoreSourceControlSettings::OnAutoUndoChanged(bool bEnabled)
{
	FLoreSourceControlModule::Get().SetAutoUndoOnFailedCheckout(bEnabled);
	FLoreSourceControlModule::Get()
		.OnConfigurationSettingChanged()
		.Broadcast(FName(TEXT("bAutoUndoOnFailedCheckout")), bEnabled);

	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(
			TEXT("Editor.Usage.SourceControl.Settings"),
			TEXT("AutoUndo"),
			bEnabled ? TEXT("True") : TEXT("False")
		);
	}
}

FText SLoreSourceControlSettings::GetAutoUndoCheckBoxToolTipText() const
{
	return IsRewound() ? LOCTEXT("AutoUndoDisabled_ToolTip", "This setting does not apply and cannot be changed while in a rewound state.") : GetAutoUndoDescription();
}

FText SLoreSourceControlSettings::GetAutoUndoDescription()
{
	return LOCTEXT("AutoUndo_Tooltip", "Automatically undo operations on assets that cannot be checked out.");
}

bool SLoreSourceControlSettings::IsAutoBackupTogglable() const
{
	return true;
}

ECheckBoxState SLoreSourceControlSettings::IsAutoBackupChecked() const
{
	const bool bAutoBackupEnabled = FLoreSourceControlModule::Get().GetAutoBackupOnSave();

	return bAutoBackupEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SLoreSourceControlSettings::OnAutoBackupChanged(ECheckBoxState InValue)
{
	const bool bAutoBackupEnabled = InValue == ECheckBoxState::Checked;
	OnAutoBackupChanged(bAutoBackupEnabled);
}

void SLoreSourceControlSettings::OnAutoBackupChanged(bool bEnabled)
{
	FLoreSourceControlModule::Get().SetAutoBackupOnSave(bEnabled);
	FLoreSourceControlModule::Get()
		.OnConfigurationSettingChanged()
		.Broadcast(FName(TEXT("bAutoBackupOnSave")), bEnabled);

	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(
			TEXT("Editor.Usage.SourceControl.Settings"),
			TEXT("AutoBackup"),
			bEnabled ? TEXT("True") : TEXT("False")
		);
	}
}

FText SLoreSourceControlSettings::GetAutoBackupCheckBoxToolTipText() const
{
	return GetAutoBackupDescription();
}

FText SLoreSourceControlSettings::GetAutoBackupDescription()
{
	return LOCTEXT("AutoBackup_Tooltip", "Automatically backup changes with each save. When disabled, backups will only made on certain source control interactions.");
}

bool SLoreSourceControlSettings::IsAutoBackupOnExternalSaveTogglable() const
{
	return IsAutoBackupChecked() == ECheckBoxState::Checked;
}

ECheckBoxState SLoreSourceControlSettings::IsAutoBackupOnExternalSaveChecked() const
{
	const bool bAutoBackupOnExternalSaveEnabled = FLoreSourceControlModule::Get().GetAutoBackupOnExternalSave();

	return bAutoBackupOnExternalSaveEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SLoreSourceControlSettings::OnAutoBackupOnExternalSaveChanged(ECheckBoxState InValue)
{
	const bool bAutoBackupOnExternalSaveEnabled = InValue == ECheckBoxState::Checked;
	OnAutoBackupOnExternalSaveChanged(bAutoBackupOnExternalSaveEnabled);
}

void SLoreSourceControlSettings::OnAutoBackupOnExternalSaveChanged(bool bEnabled)
{
	FLoreSourceControlModule::Get().SetAutoBackupOnExternalSave(bEnabled);
	FLoreSourceControlModule::Get()
		.OnConfigurationSettingChanged()
		.Broadcast(FName(TEXT("bAutoBackupOnExternalSave")), bEnabled);

	if (FEngineAnalytics::IsAvailable())
	{
		FEngineAnalytics::GetProvider().RecordEvent(
			TEXT("Editor.Usage.SourceControl.Settings"),
			TEXT("AutoBackupOnExternalSave"),
			bEnabled ? TEXT("True") : TEXT("False")
		);
	}
}

FText SLoreSourceControlSettings::GetAutoBackupOnExternalSaveCheckBoxToolTipText() const
{
	return IsAutoBackupOnExternalSaveTogglable()
		? GetAutoBackupOnExternalSaveDescription()
		: LOCTEXT("AutoBackupOnExternalSaveDisabled_ToolTip", "This setting requires automatic backups to be enabled.");
}

FText SLoreSourceControlSettings::GetAutoBackupOnExternalSaveDescription()
{
	return LOCTEXT("AutoBackupOnExternalSave_Tooltip", "Automatically backup changes when a file is edited outside the editor, such as Verse or localization files. When disabled, those changes are backed up with the next editor save.");
}

#if !UE_BUILD_SHIPPING
FText SLoreSourceControlSettings::GetBackendServerOverrideDescription()
{
	return LOCTEXT("BackendServerOverride_Tooltip", "Set the LORE_UE_SERVER environment variable before launching the editor to direct it to a custom Lore server.");
}
#endif

bool SLoreSourceControlSettings::IsRewound() const
{
	return FLoreSourceControlModule::Get().GetClientInfo().IsLocalRewound();
}

#undef LOCTEXT_NAMESPACE
