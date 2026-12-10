// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseEditorSettingsDetails.h"
#include "ISolarisEditorModule.h"
#include "IVerseEditorAccessor.h"
#include "VerseEditorAccessors.h"
#include "VerseEditorSettings.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "PropertyHandle.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseEditorSettingsDetails"

namespace
{
	IVerseEditorAccessor* FindAccessor(const FName Id)
	{
		for (IVerseEditorAccessor* Accessor : ISolarisEditorModule::Get().GetVerseEditorAccessors())
		{
			if (Accessor->GetFName() == Id)
			{
				return Accessor;
			}
		}
		return nullptr;
	}

	FText DefaultLabel()
	{
		const IVerseEditorAccessor* Default = FindAccessor(GetDefaultVerseEditorId());
		return FText::Format(LOCTEXT("DefaultLabel", "Default ({0})"),
			Default ? Default->GetNameText() : FText::FromName(GetDefaultVerseEditorId()));
	}

	FText NotLoadedLabel(const FName Id)
	{
		return FText::Format(LOCTEXT("NotLoadedLabel", "{0} (not loaded)"), FText::FromName(Id));
	}
}

TSharedRef<IDetailCustomization> FVerseEditorSettingsDetails::MakeInstance()
{
	return MakeShareable(new FVerseEditorSettingsDetails());
}

void FVerseEditorSettingsDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	const TSharedRef<IPropertyHandle> PreferredHandle = DetailBuilder.GetProperty(UVerseEditorSettings::GetPreferredVerseEditorPropertyName());
	DetailBuilder.HideProperty(PreferredHandle);

	RebuildOptions();

	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory("Code");
	Category.AddCustomRow(LOCTEXT("VerseEditorFilterString", "Verse Editor"))
	.NameContent()
	[
		PreferredHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.MinDesiredWidth(250.f)
	[
		SAssignNew(ComboBox, SComboBox<FEditorOptionPtr>)
		.ToolTipText(LOCTEXT("VerseEditorToolTip", "Choose which editor opens .verse files."))
		.OptionsSource(&Options)
		.OnComboBoxOpening(this, &FVerseEditorSettingsDetails::OnComboBoxOpening)
		.OnSelectionChanged(this, &FVerseEditorSettingsDetails::OnSelectionChanged)
		.OnGenerateWidget(this, &FVerseEditorSettingsDetails::OnGenerateWidget)
		.ContentPadding(2.f)
		.Content()
		[
			SNew(STextBlock)
			.Text(this, &FVerseEditorSettingsDetails::GetSelectedText)
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
	];
}

void FVerseEditorSettingsDetails::RebuildOptions()
{
	Options.Reset();

	Options.Add(MakeShared<FEditorOption>(FEditorOption{ NAME_None, DefaultLabel(),
		LOCTEXT("DefaultTip", "The Custom Command Line if one is set in Verse Scripting settings, otherwise Visual Studio Code."), true }));

	const FName Preferred = UVerseEditorSettings::GetPreferredVerseEditor();
	bool bPreferredRegistered = Preferred.IsNone();
	for (const IVerseEditorAccessor* Accessor : ISolarisEditorModule::Get().GetVerseEditorAccessors())
	{
		bPreferredRegistered |= Accessor->GetFName() == Preferred;
		Options.Add(MakeShared<FEditorOption>(FEditorOption{ Accessor->GetFName(), Accessor->GetNameText(), Accessor->GetDescriptionText(), Accessor->IsAvailable() }));
	}

	// Keep a saved choice visible even when its plugin is not loaded, so it is clear why the default is used.
	if (!bPreferredRegistered)
	{
		Options.Add(MakeShared<FEditorOption>(FEditorOption{ Preferred, NotLoadedLabel(Preferred),
			LOCTEXT("NotLoadedTip", "The plugin that provides this editor is not loaded. Verse files open in the default editor until it is."), false }));
	}
}

void FVerseEditorSettingsDetails::OnComboBoxOpening()
{
	RebuildOptions();
	if (ComboBox.IsValid())
	{
		ComboBox->RefreshOptions();
	}
}

TSharedRef<SWidget> FVerseEditorSettingsDetails::OnGenerateWidget(FEditorOptionPtr Option)
{
	return SNew(STextBlock)
		.Text(Option->Label)
		.ToolTipText(Option->Tooltip)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.ColorAndOpacity(Option->bEnabled ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground());
}

void FVerseEditorSettingsDetails::OnSelectionChanged(FEditorOptionPtr Option, ESelectInfo::Type SelectInfo)
{
	if (!Option.IsValid() || SelectInfo == ESelectInfo::Direct)
	{
		return;
	}
	// Validates the ID (a "not loaded" entry is refused and the setting is left alone) and saves the config.
	ISolarisEditorModule::Get().SetPreferredVerseEditor(Option->Id);
}

FText FVerseEditorSettingsDetails::GetSelectedText() const
{
	const FName Preferred = UVerseEditorSettings::GetPreferredVerseEditor();
	if (Preferred.IsNone())
	{
		return DefaultLabel();
	}
	if (const IVerseEditorAccessor* Accessor = FindAccessor(Preferred))
	{
		return Accessor->IsAvailable()
			? Accessor->GetNameText()
			: FText::Format(LOCTEXT("UnavailableLabel", "{0} (unavailable)"), Accessor->GetNameText());
	}
	return NotLoadedLabel(Preferred);
}

#undef LOCTEXT_NAMESPACE
