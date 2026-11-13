// Copyright Epic Games, Inc. All Rights Reserved.

#include "UI/SCascadeConvertOptionsDialog.h"

#include "Editor.h"
#include "Misc/ConfigCacheIni.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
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
	const TCHAR* GConfigRandomParameterModeKey = TEXT("RandomParameterMode");

	// A grid label that toggles its checkbox when clicked, like an inline checkbox label.
	TSharedRef<SWidget> MakeCheckBoxLabel(const FText& Label, const FText& Tooltip, TFunction<void()> Toggle)
	{
		return SNew(SBorder)
			.BorderImage(FAppStyle::GetNoBrush())
			.Padding(0.0f)
			.Cursor(EMouseCursor::Hand)
			.OnMouseButtonDown_Lambda([Toggle](const FGeometry&, const FPointerEvent& MouseEvent)
			{
				if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
				{
					return FReply::Unhandled();
				}
				Toggle();
				return FReply::Handled();
			})
			[
				SNew(STextBlock).Text(Label).ToolTipText(Tooltip)
			];
	}

	FText GetRandomParameterModeText(ECascadeConvRandomParameterMode Mode)
	{
		switch (Mode)
		{
		case ECascadeConvRandomParameterMode::IgnoreAndWarn:
			return LOCTEXT("RandomParameterIgnore", "Ignore random parameters and warn");
		case ECascadeConvRandomParameterMode::LowWithMarkerValue:
			return LOCTEXT("RandomParameterMarker", "Add _Low parameters with an unset marker value");
		case ECascadeConvRandomParameterMode::LowWithBoolGate:
			return LOCTEXT("RandomParameterBool", "Add _Low and _UseRange parameters");
		default:
			checkNoEntry();
			return FText::GetEmpty();
		}
	}

	FText GetRandomParameterModeTooltip(ECascadeConvRandomParameterMode Mode)
	{
		switch (Mode)
		{
		case ECascadeConvRandomParameterMode::IgnoreAndWarn:
			return LOCTEXT("RandomParameterIgnoreTooltip", "Cascade parameter distributions become a single User.<Name> parameter. A Blueprint that passes Scalar Rand or Vector Rand gets the upper bound only, and the conversion warns.");
		case ECascadeConvRandomParameterMode::LowWithMarkerValue:
			return LOCTEXT("RandomParameterMarkerTooltip", "Also add User.<Name>_Low, defaulting to 1000000000 to mean unset. Blueprints migrated with Scalar Rand or Vector Rand set it, and each particle picks between <Name>_Low and <Name> like Cascade; plain values leave it unset and use <Name>. No migration changes are needed.");
		case ECascadeConvRandomParameterMode::LowWithBoolGate:
			return LOCTEXT("RandomParameterBoolTooltip", "Also add User.<Name>_Low (defaulting to the Cascade value) and a User.<Name>_UseRange bool. When _UseRange is true each particle picks between <Name>_Low and <Name> like Cascade. Whatever drives the system must set _UseRange for Rand parameters.");
		default:
			return FText::GetEmpty();
		}
	}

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

	RandomParameterModes = {
		MakeShared<ECascadeConvRandomParameterMode>(ECascadeConvRandomParameterMode::IgnoreAndWarn),
		MakeShared<ECascadeConvRandomParameterMode>(ECascadeConvRandomParameterMode::LowWithMarkerValue),
		MakeShared<ECascadeConvRandomParameterMode>(ECascadeConvRandomParameterMode::LowWithBoolGate),
	};
	int32 LastRandomParameterMode = 0;
	GConfig->GetInt(GConfigSection, GConfigRandomParameterModeKey, LastRandomParameterMode, GEditorPerProjectIni);
	const int32 RandomParameterModeIndex = RandomParameterModes.IsValidIndex(LastRandomParameterMode) ? LastRandomParameterMode : 0;
	Options.RandomParameterMode = *RandomParameterModes[RandomParameterModeIndex];

	const FMargin OptionLabelPadding(0.0f, 0.0f, 16.0f, 6.0f);
	const FMargin OptionValuePadding(0.0f, 0.0f, 0.0f, 6.0f);
	const FText MaterialUsageTooltip = LOCTEXT("MaterialUsageTooltip", "How to handle materials that lack the Niagara usage flags the converted renderers need. Hover each choice for details.");
	const FText LightweightTooltip = LOCTEXT("LightweightTooltip", "Convert eligible emitters to Lightweight (stateless) emitters. Emitters that map cleanly to the stateless pipeline are emitted as Lightweight emitters; emitters that use unsupported features (events, skeletal sampling, vector fields, etc.) fall back to the stateful stack.");
	const FText WorldSpaceLightweightTooltip = LOCTEXT("WorldSpaceLightweightTooltip", "Stateless emitters always simulate in local space. By default a world-space Cascade emitter falls back to the stateful stack; enable this to convert it to Lightweight anyway (position-affecting motion may differ).");
	const FText BindActorParametersTooltip = LOCTEXT("BindActorParametersTooltip", "Expose actor parameters as Niagara user parameters. When a Cascade module selects its source object from a named actor parameter (e.g. the bone/socket source mesh), create a matching Object user parameter and bind the data interface to it. When disabled, the parameter is skipped and noted in the conversion log.");
	const FText RandomParameterTooltip = LOCTEXT("RandomParameterTooltip", "How Cascade parameter distributions handle Blueprints that pass Scalar Rand or Vector Rand instance parameters. Hover each choice for details.");
	const FText ShowWarningsTooltip = LOCTEXT("ShowWarningsTooltip", "After the batch finishes, show created or updated materials and their enabled usage flags, alongside conversion warnings and errors, sorted by asset, emitter, then message.");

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
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SGridPanel)
					.FillColumn(1, 1.0f)
					+ SGridPanel::Slot(0, 0).VAlign(VAlign_Center).Padding(OptionLabelPadding)
					[
						SNew(STextBlock).Text(LOCTEXT("MaterialUsageLabel", "Material usage")).ToolTipText(MaterialUsageTooltip)
					]
					+ SGridPanel::Slot(1, 0).VAlign(VAlign_Center).Padding(OptionValuePadding)
					[
						SNew(SComboBox<TSharedPtr<ECascadeConvMaterialUsagePolicy>>)
						.OptionsSource(&MaterialUsagePolicies)
						.InitiallySelectedItem(MaterialUsagePolicies[0])
						.ToolTipText_Lambda([this]() { return GetMaterialUsagePolicyTooltip(Options.MaterialUsagePolicy); })
						.OnGenerateWidget_Lambda([](TSharedPtr<ECascadeConvMaterialUsagePolicy> Policy)
						{
							return SNew(STextBlock).Text(GetMaterialUsagePolicyText(*Policy)).ToolTipText(GetMaterialUsagePolicyTooltip(*Policy));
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
					+ SGridPanel::Slot(0, 1).VAlign(VAlign_Center).Padding(OptionLabelPadding)
					[
						MakeCheckBoxLabel(LOCTEXT("Lightweight", "Lightweight emitters"), LightweightTooltip, [this]() { Options.bConvertToLightweightEmitters = !Options.bConvertToLightweightEmitters; })
					]
					+ SGridPanel::Slot(1, 1).VAlign(VAlign_Center).Padding(OptionValuePadding)
					[
						SNew(SCheckBox).ToolTipText(LightweightTooltip).IsChecked(this, &SCascadeConvertOptionsDialog::GetLightweightCheckState).OnCheckStateChanged(this, &SCascadeConvertOptionsDialog::OnLightweightCheckChanged)
					]
					+ SGridPanel::Slot(0, 2).VAlign(VAlign_Center).Padding(OptionLabelPadding)
					[
						SNew(SBox)
						.IsEnabled(this, &SCascadeConvertOptionsDialog::IsWorldSpaceLightweightEnabled)
						[
							MakeCheckBoxLabel(LOCTEXT("WorldSpaceLightweight", "Include world-space emitters"), WorldSpaceLightweightTooltip, [this]() { if (IsWorldSpaceLightweightEnabled()) { Options.bConvertWorldSpaceToLightweight = !Options.bConvertWorldSpaceToLightweight; } })
						]
					]
					+ SGridPanel::Slot(1, 2).VAlign(VAlign_Center).Padding(OptionValuePadding)
					[
						SNew(SCheckBox).ToolTipText(WorldSpaceLightweightTooltip).IsEnabled(this, &SCascadeConvertOptionsDialog::IsWorldSpaceLightweightEnabled).IsChecked(this, &SCascadeConvertOptionsDialog::GetWorldSpaceLightweightCheckState).OnCheckStateChanged(this, &SCascadeConvertOptionsDialog::OnWorldSpaceLightweightCheckChanged)
					]
					+ SGridPanel::Slot(0, 3).VAlign(VAlign_Center).Padding(OptionLabelPadding)
					[
						MakeCheckBoxLabel(LOCTEXT("BindActorParameters", "Expose actor parameters"), BindActorParametersTooltip, [this]() { Options.bBindActorParametersToUserParameters = !Options.bBindActorParametersToUserParameters; })
					]
					+ SGridPanel::Slot(1, 3).VAlign(VAlign_Center).Padding(OptionValuePadding)
					[
						SNew(SCheckBox).ToolTipText(BindActorParametersTooltip).IsChecked(this, &SCascadeConvertOptionsDialog::GetBindActorParametersCheckState).OnCheckStateChanged(this, &SCascadeConvertOptionsDialog::OnBindActorParametersCheckChanged)
					]
					+ SGridPanel::Slot(0, 4).VAlign(VAlign_Center).Padding(OptionLabelPadding)
					[
						SNew(STextBlock).Text(LOCTEXT("RandomParameterLabel", "Random parameters")).ToolTipText(RandomParameterTooltip)
					]
					+ SGridPanel::Slot(1, 4).VAlign(VAlign_Center).Padding(OptionValuePadding)
					[
						SNew(SComboBox<TSharedPtr<ECascadeConvRandomParameterMode>>)
						.OptionsSource(&RandomParameterModes)
						.InitiallySelectedItem(RandomParameterModes[RandomParameterModeIndex])
						.ToolTipText_Lambda([this]() { return GetRandomParameterModeTooltip(Options.RandomParameterMode); })
						.OnGenerateWidget_Lambda([](TSharedPtr<ECascadeConvRandomParameterMode> Mode)
						{
							return SNew(STextBlock).Text(GetRandomParameterModeText(*Mode)).ToolTipText(GetRandomParameterModeTooltip(*Mode));
						})
						.OnSelectionChanged_Lambda([this](TSharedPtr<ECascadeConvRandomParameterMode> Mode, ESelectInfo::Type)
						{
							if (Mode.IsValid())
							{
								Options.RandomParameterMode = *Mode;
							}
						})
						[
							SNew(STextBlock).Text_Lambda([this]() { return GetRandomParameterModeText(Options.RandomParameterMode); })
						]
					]
					+ SGridPanel::Slot(0, 5).VAlign(VAlign_Center).Padding(OptionLabelPadding)
					[
						MakeCheckBoxLabel(LOCTEXT("ShowWarnings", "Show summary window"), ShowWarningsTooltip, [this]() { Options.bShowWarningsWindow = !Options.bShowWarningsWindow; })
					]
					+ SGridPanel::Slot(1, 5).VAlign(VAlign_Center).Padding(OptionValuePadding)
					[
						SNew(SCheckBox).ToolTipText(ShowWarningsTooltip).IsChecked(this, &SCascadeConvertOptionsDialog::GetShowWarningsCheckState).OnCheckStateChanged(this, &SCascadeConvertOptionsDialog::OnShowWarningsCheckChanged)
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
		GConfig->SetInt(GConfigSection, GConfigRandomParameterModeKey, static_cast<int32>(Options.RandomParameterMode), GEditorPerProjectIni);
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
