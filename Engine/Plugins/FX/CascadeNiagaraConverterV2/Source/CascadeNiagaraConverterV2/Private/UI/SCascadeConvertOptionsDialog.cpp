// Copyright Epic Games, Inc. All Rights Reserved.

#include "UI/SCascadeConvertOptionsDialog.h"

#include "Editor.h"
#include "IStructureDetailsView.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "CascadeConvertOptionsDialog"

namespace SCascadeConvertOptionsDialogPrivate
{
	const TCHAR* GConfigSection = TEXT("CascadeNiagaraConverterV2");

	// Each option is remembered under its property name.
	void LoadOptions(FCascadeConvOptions& Options)
	{
		for (TFieldIterator<FProperty> It(FCascadeConvOptions::StaticStruct()); It; ++It)
		{
			FString Value;
			if (GConfig->GetString(GConfigSection, *It->GetName(), Value, GEditorPerProjectIni))
			{
				It->ImportText_InContainer(*Value, &Options, nullptr, PPF_None);
			}
		}

		// Updating shared assets requires a fresh choice for each conversion.
		Options.MaterialUsagePolicy = ECascadeConvMaterialUsagePolicy::CreateCopies;
	}

	void SaveOptions(const FCascadeConvOptions& Options)
	{
		for (TFieldIterator<FProperty> It(FCascadeConvOptions::StaticStruct()); It; ++It)
		{
			FString Value;
			It->ExportText_InContainer(0, Value, &Options, nullptr, nullptr, PPF_None);
			GConfig->SetString(GConfigSection, *It->GetName(), *Value, GEditorPerProjectIni);
		}
	}
}

void SCascadeConvertOptionsDialog::Construct(const FArguments& InArgs)
{
	using namespace SCascadeConvertOptionsDialogPrivate;

	LoadOptions(Options);

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	DetailsView = PropertyEditor.CreateStructureDetailView(DetailsViewArgs, FStructureDetailsViewArgs(), MakeShared<FStructOnScope>(FCascadeConvOptions::StaticStruct(), reinterpret_cast<uint8*>(&Options)));

	SWindow::Construct(SWindow::FArguments()
		.Title(LOCTEXT("Title", "Convert To Niagara (V2) - Options"))
		.SupportsMinimize(false)
		.SupportsMaximize(false)
		.SizingRule(ESizingRule::UserSized)
		.ClientSize(FVector2f(560.0f, 380.0f))
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(12.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().FillHeight(1.0f)
				[
					DetailsView->GetWidget().ToSharedRef()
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
		SCascadeConvertOptionsDialogPrivate::SaveOptions(Options);
	}
	RequestDestroyWindow();
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
