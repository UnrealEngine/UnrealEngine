// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabEditorModeToolkit.h"

#include "Entity.h"
#include "EntityPrefab.h"
#include "Prefabs/EntityPrefabEditorMode.h"
#include "SceneGraphEditorSettings.h"
#include "Styling/SlateIconFinder.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Dialog/SCustomDialog.h"
#include "Dialog/SMessageDialog.h"

#define LOCTEXT_NAMESPACE "EntityPrefabEditorMode"

static FText GetOverlayText(TNotNull<UEntityPrefabEditorMode*> Mode)
{
	TStringBuilder<128> Text;
	const TArray<UEntityPrefabEditorMode::FEntry>& Entries = Mode->GetEntries();
	for (size_t Index = 0, End = Entries.Num(); Index < End; ++Index)
	{
		const UEntityPrefabEditorMode::FEntry& Entry = Entries[Index];
		checkf(Entry.Archetype != nullptr, TEXT("Expected archetype entity to be non-null."));
		const UClass* ArchetypeClass = Entry.Archetype->GetClass();
		checkf(ArchetypeClass != nullptr, TEXT("Expected class to be non-null."));
		const UObject* Blueprint = ArchetypeClass->ClassGeneratedBy;
		checkf(Blueprint != nullptr, TEXT("Expected blueprint to be non-null."));

		Text.Append(Blueprint->GetName());
		if (Index < End - 1)
		{
			Text.Append(" -> ");
		}
	}
	return FText::FromString(*Text);
}

static FReply OnExit(TNotNull<UEntityPrefabEditorMode*> Mode, bool bDiscard)
{
	Mode->Deactivate(bDiscard ? UEntityPrefabEditorMode::EHandleChanges::Discard : UEntityPrefabEditorMode::EHandleChanges::Save);
	return FReply::Handled();
}

static FReply OnStepInto(TNotNull<UEntityPrefabEditorMode*> Mode)
{
	Mode->StepIntoSelection();
	return FReply::Handled();
}

static bool IsStepIntoEnabled(TNotNull<UEntityPrefabEditorMode*> Mode)
{
	return Mode->CanStepIntoSelection();
}

static FReply OnStepOut(TNotNull<UEntityPrefabEditorMode*> Mode)
{
	Mode->StepOut();
	return FReply::Handled();
}

static bool IsStepOutEnabled(TNotNull<UEntityPrefabEditorMode*> Mode)
{
	return Mode->GetEntries().Num() > 1;
}

FEntityPrefabEditorModeToolkit::~FEntityPrefabEditorModeToolkit()
{
	if (IsHosted() && ViewportOverlayWidget.IsValid())
	{
		GetToolkitHost()->RemoveViewportOverlayWidget(ViewportOverlayWidget.ToSharedRef());
	}
}

EAppReturnType::Type FEntityPrefabEditorModeToolkit::PromptCloseEditors()
{
	TSharedRef<SMessageDialog> Dialog = SNew(SMessageDialog)
		.Icon(FAppStyle::Get().GetBrush("Icons.WarningWithColor.Large"))
		.Title(LOCTEXT("CloseEditorsTitle", "Start In-Place Editing"))
		.Message(LOCTEXT("CloseEditorsText", "To edit the entity prefab in-place, other Editors using this asset must be closed. Do you want to automatically close those Editors?"))
		.Buttons({
			SCustomDialog::FButton(LOCTEXT("CloseEditorsClose", "Close Editors"))
				.SetButtonRole(SCustomDialog::EButtonRole::Confirm)
				.SetPrimary(true),
			SCustomDialog::FButton(LOCTEXT("CloseEditorsCancel", "Cancel"))
				.SetButtonRole(SCustomDialog::EButtonRole::Cancel)
				.SetPrimary(false),
			});

	return Dialog->ShowModal() == 0 ? EAppReturnType::Yes : EAppReturnType::Cancel;
}

EAppReturnType::Type FEntityPrefabEditorModeToolkit::PromptExitInPlaceEditing(bool bHasUnsavedChanges)
{
	TArray<SCustomDialog::FButton> Buttons;
	if (bHasUnsavedChanges)
	{
		Buttons.Add(SCustomDialog::FButton(LOCTEXT("ExitInPlaceSave", "Save and Close"))
			.SetButtonRole(SCustomDialog::EButtonRole::Confirm)
			.SetPrimary(true));
		Buttons.Add(SCustomDialog::FButton(LOCTEXT("ExitInPlaceDiscard", "Discard and Close")));
	}
	else
	{
		Buttons.Add(SCustomDialog::FButton(LOCTEXT("ExitInPlaceClose", "Close In-Place Editing"))
			.SetButtonRole(SCustomDialog::EButtonRole::Confirm)
			.SetPrimary(true));
	}
	Buttons.Add(SCustomDialog::FButton(LOCTEXT("ExitInPlaceCancel", "Cancel"))
		.SetButtonRole(SCustomDialog::EButtonRole::Cancel));

	TSharedRef<SMessageDialog> Dialog = SNew(SMessageDialog)
		.Icon(FAppStyle::Get().GetBrush("Icons.WarningWithColor.Large"))
		.Title(LOCTEXT("ExitInPlaceTitle", "Open Prefab Editor"))
		.Message(bHasUnsavedChanges
			? LOCTEXT("ExitInPlaceUnsavedText", "This entity prefab is being edited in-place. To open it in the Prefab Editor, in-place editing must be closed. In-place editing has unsaved changes. Do you want to save them?")
			: LOCTEXT("ExitInPlaceText", "This entity prefab is being edited in-place. To open it in the Prefab Editor, in-place editing must be closed. Do you want to close in-place editing?"))
		.Buttons(MoveTemp(Buttons));

	const int32 PressedButton = Dialog->ShowModal();
	return PressedButton == 0 ? EAppReturnType::Yes : (bHasUnsavedChanges && PressedButton == 1) ? EAppReturnType::No : EAppReturnType::Cancel;
}

void FEntityPrefabEditorModeToolkit::Init(const TSharedPtr<IToolkitHost>& InitToolkitHost, TWeakObjectPtr<UEdMode> InOwningMode)
{
	FModeToolkit::Init(InitToolkitHost, InOwningMode);

	TNotNull<UEntityPrefabEditorMode*> Mode = CastChecked<UEntityPrefabEditorMode>(InOwningMode.Get());

	// ViewportOverlay
	SAssignNew(ViewportOverlayWidget, SHorizontalBox)
		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(0.0f, 0.0f, 0.f, 15.f))
		[
			SNew(SBorder)
				.BorderImage(FAppStyle::Get().GetBrush("EditorViewport.OverlayBrush"))
				.Padding(8.f)
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(FMargin(4.f, 0.f, 0.f, 0.f))
						[
							SNew(SImage)
								.Image(FSlateIconFinder::FindIconBrushForClass(UEntityPrefab::StaticClass()))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(FMargin(8.f, 0.f, 0.f, 0.f))
						[
							SNew(STextBlock)
								.Text_Static(&GetOverlayText, Mode)
						]
						 + SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(FMargin(8.0, 0.f, 0.f, 0.f))
						[
							SNew(SButton)
								.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
								.TextStyle(FAppStyle::Get(), "DialogButtonText")
								.Text(LOCTEXT("SaveButtonText", "Save"))
								.ToolTipText(LOCTEXT("SaveButtonText", "Save"))
								.HAlign(HAlign_Center)
								.OnClicked_Static(&OnExit, Mode, false)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(FMargin(4.0, 0.f, 4.f, 0.f))
						[
							SNew(SButton)
								.TextStyle(FAppStyle::Get(), "DialogButtonText")
								.Text(LOCTEXT("CancelButtonText", "Cancel"))
								.ToolTipText(LOCTEXT("CancelButtonText", "Cancel"))
								.HAlign(HAlign_Center)
								.OnClicked_Static(&OnExit, Mode, true)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(FMargin(4.0, 0.f, 4.f, 0.f))
						[
							SNew(SButton)
								.TextStyle(FAppStyle::Get(), "DialogButtonText")
								.Text(LOCTEXT("StepIntoButtonText", "Step Into"))
								.ToolTipText(LOCTEXT("StepIntoButtonText", "Step Into"))
								.HAlign(HAlign_Center)
								.OnClicked_Static(&OnStepInto, Mode)
								.IsEnabled_Static(&IsStepIntoEnabled, Mode)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(FMargin(4.0, 0.f, 4.f, 0.f))
						[
							SNew(SButton)
								.TextStyle(FAppStyle::Get(), "DialogButtonText")
								.Text(LOCTEXT("StepOutButtonText", "Step Out"))
								.ToolTipText(LOCTEXT("StepOutButtonText", "Step Out"))
								.HAlign(HAlign_Center)
								.OnClicked_Static(&OnStepOut, Mode)
								.IsEnabled_Static(&IsStepOutEnabled, Mode)
						]

						// Add an "isolate render" toggle button
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SCheckBox)
							.Style(&FAppStyle::Get(), "SlimPaletteToolBarStyle.ToggleButton")
							.Padding(4.f)
							.ToolTipText(LOCTEXT("IsolateSelectionToggle_Tooltip", "Enable/disable isolated rendering of the prefab."))
							.OnCheckStateChanged_Lambda([](ECheckBoxState NewCheckedState)
							{
								if (USceneGraphEditorSettings* Settings = GetMutableDefault<USceneGraphEditorSettings>())
								{
									bool bIsChecked = (NewCheckedState == ECheckBoxState::Checked);
									if (Settings->bIsolateSelectionWhenEditingInPlace != bIsChecked)
									{
										Settings->bIsolateSelectionWhenEditingInPlace = bIsChecked;
										Settings->PostEditChange(); // notifies mode
										Settings->SaveConfig();
									}
								}
							})
							.IsChecked_Lambda([]() -> ECheckBoxState 
							{
								if (const USceneGraphEditorSettings* Settings = GetDefault<USceneGraphEditorSettings>())
								{
									return Settings->bIsolateSelectionWhenEditingInPlace ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
								}
								return ECheckBoxState::Undetermined;
							})
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush("ShowFlagsMenu.MediaPlanes"))
							]
						]
				]
		];

	GetToolkitHost()->AddViewportOverlayWidget(ViewportOverlayWidget.ToSharedRef());
}

FName FEntityPrefabEditorModeToolkit::GetToolkitFName() const
{
	return FName("EntityPrefabEditorModeToolkit");
}
FText FEntityPrefabEditorModeToolkit::GetBaseToolkitName() const
{
	return LOCTEXT("ToolkitDisplayName", "Entity Prefab Editor Mode");
}

void FEntityPrefabEditorModeToolkit::RequestModeUITabs()
{
	// no tabs
}

#undef LOCTEXT_NAMESPACE
