// Copyright Epic Games, Inc. All Rights Reserved.

#include "UI/SCascadeConvertOptionsDialog.h"

#include "Editor.h"
#include "Misc/ConfigCacheIni.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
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

	FText GetMaterialUsagePolicyText(ECascadeConvMaterialUsagePolicy Policy)
	{
		switch (Policy)
		{
		case ECascadeConvMaterialUsagePolicy::CreateCopies:
			return LOCTEXT("MaterialCopies", "Create compatible material copies");
		case ECascadeConvMaterialUsagePolicy::UpdateExisting:
			return LOCTEXT("MaterialUpdate", "Update existing materials");
		case ECascadeConvMaterialUsagePolicy::Preserve:
			return LOCTEXT("MaterialPreserve", "Preserve existing materials");
		default:
			checkNoEntry();
			return FText::GetEmpty();
		}
	}

	FText GetMaterialUsagePolicyTooltip(ECascadeConvMaterialUsagePolicy Policy)
	{
		switch (Policy)
		{
		case ECascadeConvMaterialUsagePolicy::CreateCopies:
			return LOCTEXT("MaterialCopiesTooltip", "Reuse materials that already support the required Niagara renderers. If usage flags are missing, create a compatible material instance beside the converted system and enable the required flags on it.\n\nFor an existing constant material instance, copy its overrides and retain its parent. Unsupported material types or restricted instance permutations report a conversion error. Renderers within one converted system that use the same source material share one copy. Save the new material instances along with the converted system; the converter leaves the original materials and source meshes unchanged.");
		case ECascadeConvMaterialUsagePolicy::UpdateExisting:
			return LOCTEXT("MaterialUpdateTooltip", "Keep the existing material assignments and enable missing Niagara usage flags directly on the referenced materials or material instances. Updating an instance leaves its parent unchanged.\n\nThis modifies shared assets used by other effects and may compile additional shaders. Save the changed materials along with the converted system. This option must be selected again for each conversion.");
		case ECascadeConvMaterialUsagePolicy::Preserve:
			return LOCTEXT("MaterialPreserveTooltip", "Keep the existing material assignments without creating copies or requesting usage-flag changes. Missing Niagara usage flags are reported as conversion errors, and affected renderers may display the default material.\n\nUse this option to review and fix material compatibility yourself. The batch converter reports failure and does not save an unsuccessful conversion. Any automatic material-usage updates configured in the editor still apply.");
		default:
			return FText::GetEmpty();
		}
	}
}

void SCascadeConvertOptionsDialog::Construct(const FArguments& InArgs)
{
	// Updating shared assets requires a fresh choice for each conversion.
	MaterialUsagePolicies = {
		MakeShared<ECascadeConvMaterialUsagePolicy>(ECascadeConvMaterialUsagePolicy::CreateCopies),
		MakeShared<ECascadeConvMaterialUsagePolicy>(ECascadeConvMaterialUsagePolicy::UpdateExisting),
		MakeShared<ECascadeConvMaterialUsagePolicy>(ECascadeConvMaterialUsagePolicy::Preserve),
	};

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
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
				[
					SNew(STextBlock).Text(LOCTEXT("MaterialUsageLabel", "Material usage"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
				[
					SNew(SComboBox<TSharedPtr<ECascadeConvMaterialUsagePolicy>>)
					.OptionsSource(&MaterialUsagePolicies)
					.InitiallySelectedItem(MaterialUsagePolicies[0])
					.ToolTipText_Lambda([this]() { return GetMaterialUsagePolicyTooltip(Options.MaterialUsagePolicy); })
					.OnGenerateWidget_Lambda([](TSharedPtr<ECascadeConvMaterialUsagePolicy> Policy)
					{
						return SNew(STextBlock)
							.Text(GetMaterialUsagePolicyText(*Policy))
							.ToolTipText(GetMaterialUsagePolicyTooltip(*Policy));
					})
					.OnSelectionChanged_Lambda([this](TSharedPtr<ECascadeConvMaterialUsagePolicy> Policy, ESelectInfo::Type)
					{
						if (Policy.IsValid())
						{
							Options.MaterialUsagePolicy = *Policy;
						}
					})
					[
						SNew(STextBlock).Text_Lambda([this]() { return GetMaterialUsagePolicyText(Options.MaterialUsagePolicy); })
					]
				]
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
						.Text(LOCTEXT("ShowWarnings", "Show conversion summary in a window afterwards"))
						.ToolTipText(LOCTEXT("ShowWarningsTooltip", "After the batch finishes, show created or updated materials and their enabled usage flags, alongside conversion warnings and errors, sorted by asset, emitter, then message."))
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
