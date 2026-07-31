// Copyright Epic Games, Inc. All Rights Reserved.

#include "UI/SCascadeConvertOptionsDialog.h"

#include "Editor.h"
#include "Misc/ConfigCacheIni.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CascadeConvertOptionsDialog"

namespace
{
	const TCHAR* GConfigSection = TEXT("CascadeNiagaraConverterV2");
	const TCHAR* GConfigLightweightKey = TEXT("bConvertToLightweightEmitters");
	const TCHAR* GConfigWorldSpaceLightweightKey = TEXT("bConvertWorldSpaceToLightweight");
	const TCHAR* GConfigShowWarningsKey = TEXT("bShowWarningsWindow");
	const TCHAR* GConfigBindActorParametersKey = TEXT("bBindActorParametersToUserParameters");
}

void SCascadeConvertOptionsDialog::Construct(const FArguments& InArgs)
{
	// Restore the last-used choices so the dialog remembers the user's preferences across conversions.
	bool bLastLightweight = false;
	GConfig->GetBool(GConfigSection, GConfigLightweightKey, bLastLightweight, GEditorPerProjectIni);
	Options.bConvertToLightweightEmitters = bLastLightweight;

	bool bLastWorldSpaceLightweight = false;
	GConfig->GetBool(GConfigSection, GConfigWorldSpaceLightweightKey, bLastWorldSpaceLightweight, GEditorPerProjectIni);
	Options.bConvertWorldSpaceToLightweight = bLastWorldSpaceLightweight;

	bool bLastShowWarnings = false;
	GConfig->GetBool(GConfigSection, GConfigShowWarningsKey, bLastShowWarnings, GEditorPerProjectIni);
	Options.bShowWarningsWindow = bLastShowWarnings;

	bool bLastBindActorParameters = false;
	GConfig->GetBool(GConfigSection, GConfigBindActorParametersKey, bLastBindActorParameters, GEditorPerProjectIni);
	Options.bBindActorParametersToUserParameters = bLastBindActorParameters;

	SWindow::Construct(SWindow::FArguments()
		.Title(LOCTEXT("Title", "Convert To Niagara (V2) - Options"))
		.SupportsMinimize(false)
		.SupportsMaximize(false)
		.SizingRule(ESizingRule::Autosized)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(12.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
				[
					SNew(SCheckBox)
					.IsChecked(this, &SCascadeConvertOptionsDialog::GetLightweightCheckState)
					.OnCheckStateChanged(this, &SCascadeConvertOptionsDialog::OnLightweightCheckChanged)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("Lightweight", "Convert eligible emitters to Lightweight (Stateless) emitters"))
						.ToolTipText(LOCTEXT("LightweightTooltip", "Emitters that map cleanly to the stateless pipeline are emitted as Lightweight emitters; emitters that use unsupported features (events, skeletal sampling, vector fields, etc.) fall back to the stateful stack."))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(16.0f, 0.0f, 0.0f, 8.0f)
				[
					SNew(SCheckBox)
					.IsEnabled(this, &SCascadeConvertOptionsDialog::IsWorldSpaceLightweightEnabled)
					.IsChecked(this, &SCascadeConvertOptionsDialog::GetWorldSpaceLightweightCheckState)
					.OnCheckStateChanged(this, &SCascadeConvertOptionsDialog::OnWorldSpaceLightweightCheckChanged)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("WorldSpaceLightweight", "Also convert world-space emitters (motion may differ)"))
						.ToolTipText(LOCTEXT("WorldSpaceLightweightTooltip", "Stateless emitters always simulate in local space. By default a world-space Cascade emitter falls back to the stateful stack; enable this to convert it to Lightweight anyway (position-affecting motion may differ)."))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
				[
					SNew(SCheckBox)
					.IsChecked(this, &SCascadeConvertOptionsDialog::GetShowWarningsCheckState)
					.OnCheckStateChanged(this, &SCascadeConvertOptionsDialog::OnShowWarningsCheckChanged)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ShowWarnings", "Show conversion warnings in a window afterwards"))
						.ToolTipText(LOCTEXT("ShowWarningsTooltip", "After the batch finishes, open a window listing every conversion warning and error, sorted by asset, emitter, then message."))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
				[
					SNew(SCheckBox)
					.IsChecked(this, &SCascadeConvertOptionsDialog::GetBindActorParametersCheckState)
					.OnCheckStateChanged(this, &SCascadeConvertOptionsDialog::OnBindActorParametersCheckChanged)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("BindActorParameters", "Expose actor parameters as Niagara user parameters"))
						.ToolTipText(LOCTEXT("BindActorParametersTooltip", "When a Cascade module selects its source object from a named actor parameter (e.g. the bone/socket source mesh), create a matching Object user parameter and bind the data interface to it. When disabled, the parameter is skipped and noted in the conversion log."))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.0f, 8.0f, 0.0f, 0.0f)
				[
					SNew(SUniformGridPanel)
					.SlotPadding(FAppStyle::GetMargin("StandardDialog.SlotPadding"))
					.MinDesiredSlotWidth(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotWidth"))
					.MinDesiredSlotHeight(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotHeight"))
					+ SUniformGridPanel::Slot(0, 0)
					[
						SNew(SButton)
						.HAlign(HAlign_Center)
						.ContentPadding(FAppStyle::GetMargin("StandardDialog.ContentPadding"))
						.Text(LOCTEXT("Convert", "Convert"))
						.OnClicked(this, &SCascadeConvertOptionsDialog::OnButtonClick, EAppReturnType::Ok)
					]
					+ SUniformGridPanel::Slot(1, 0)
					[
						SNew(SButton)
						.HAlign(HAlign_Center)
						.ContentPadding(FAppStyle::GetMargin("StandardDialog.ContentPadding"))
						.Text(LOCTEXT("Cancel", "Cancel"))
						.OnClicked(this, &SCascadeConvertOptionsDialog::OnButtonClick, EAppReturnType::Cancel)
					]
				]
			]
		]);
}

EAppReturnType::Type SCascadeConvertOptionsDialog::ShowModal()
{
	GEditor->EditorAddModalWindow(SharedThis(this));
	return UserResponse;
}

FReply SCascadeConvertOptionsDialog::OnButtonClick(EAppReturnType::Type ButtonID)
{
	UserResponse = ButtonID;
	if (ButtonID == EAppReturnType::Ok)
	{
		GConfig->SetBool(GConfigSection, GConfigLightweightKey, Options.bConvertToLightweightEmitters, GEditorPerProjectIni);
		GConfig->SetBool(GConfigSection, GConfigWorldSpaceLightweightKey, Options.bConvertWorldSpaceToLightweight, GEditorPerProjectIni);
		GConfig->SetBool(GConfigSection, GConfigShowWarningsKey, Options.bShowWarningsWindow, GEditorPerProjectIni);
		GConfig->SetBool(GConfigSection, GConfigBindActorParametersKey, Options.bBindActorParametersToUserParameters, GEditorPerProjectIni);
	}
	RequestDestroyWindow();
	return FReply::Handled();
}

ECheckBoxState SCascadeConvertOptionsDialog::GetLightweightCheckState() const
{
	return Options.bConvertToLightweightEmitters ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SCascadeConvertOptionsDialog::OnLightweightCheckChanged(ECheckBoxState NewState)
{
	Options.bConvertToLightweightEmitters = (NewState == ECheckBoxState::Checked);
}

ECheckBoxState SCascadeConvertOptionsDialog::GetWorldSpaceLightweightCheckState() const
{
	return Options.bConvertWorldSpaceToLightweight ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SCascadeConvertOptionsDialog::OnWorldSpaceLightweightCheckChanged(ECheckBoxState NewState)
{
	Options.bConvertWorldSpaceToLightweight = (NewState == ECheckBoxState::Checked);
}

ECheckBoxState SCascadeConvertOptionsDialog::GetShowWarningsCheckState() const
{
	return Options.bShowWarningsWindow ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SCascadeConvertOptionsDialog::OnShowWarningsCheckChanged(ECheckBoxState NewState)
{
	Options.bShowWarningsWindow = (NewState == ECheckBoxState::Checked);
}

ECheckBoxState SCascadeConvertOptionsDialog::GetBindActorParametersCheckState() const
{
	return Options.bBindActorParametersToUserParameters ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SCascadeConvertOptionsDialog::OnBindActorParametersCheckChanged(ECheckBoxState NewState)
{
	Options.bBindActorParametersToUserParameters = (NewState == ECheckBoxState::Checked);
}

bool SCascadeConvertOptionsDialog::IsWorldSpaceLightweightEnabled() const
{
	// The world-space sub-option only applies when Lightweight conversion is enabled.
	return Options.bConvertToLightweightEmitters;
}

#undef LOCTEXT_NAMESPACE
