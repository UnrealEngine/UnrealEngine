// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LightingEnvironments/SCharacterLightingEnvironmentToolWidget.h"

// Engine
#include "Engine/Texture2D.h"
#include "Slate/DeferredCleanupSlateBrush.h"

// SlateCore
#include "Styling/AppStyle.h"

// Slate
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Views/STileView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"

// ToolWidgets
#include "SWarningOrErrorBox.h"
#include "SPositiveActionButton.h"

// PropertyEditor
#include "SResetToDefaultPropertyEditor.h"
#include "IDetailPropertyRow.h"

// AssetTools
#include "AssetToolsModule.h"
#include "IAssetTools.h"

// ContentBrowser
#include "IContentBrowserSingleton.h"

// UnrealEd
#include "Editor.h"
#include "FileHelpers.h"

// Engine
#include "Engine/World.h"

// Core
#include "Misc/PackageName.h"

// CharacterEditTools
#include "CharacterEditToolsLog.h"

// CharacterEditTools
#include "Tools/LightingEnvironments/CharacterLightingEnvironmentConfig.h"

// CharacterEditToolsEditor
#include "LightingEnvironments/CharacterLightingEnvironmentTool.h"

#define LOCTEXT_NAMESPACE "SCharacterLightingEnvironmentToolWidget"

SCharacterLightingEnvironmentToolWidget::SCharacterLightingEnvironmentToolWidget() = default;
SCharacterLightingEnvironmentToolWidget::~SCharacterLightingEnvironmentToolWidget() = default;

namespace
{
	/** Light-rig rotation slider bounds and the value the reset-to-default arrow restores. */
	constexpr float MinLightRotation = 0.0f;
	constexpr float MaxLightRotation = 360.0f;
	constexpr float DefaultLightRotation = 0.0f;

	/** Background colour the reset-to-default arrow restores (matches the tool's initial value). */
	const FLinearColor DefaultBackgroundColor = FLinearColor::Gray;
}

void SCharacterLightingEnvironmentToolWidget::Construct(const FArguments& InArgs)
{
	LightingEnvironment = InArgs._LightingEnvironmentTool;
	OnCreateCustomPresetDelegate = InArgs._OnCreateCustomPreset;

	// The widget is meaningless without a tool to drive; the host gates on tool validity before creating it.
	if (!LightingEnvironment.IsValid())
	{
		ChildSlot
		[
			SNullWidget::NullWidget
		];
		return;
	}

	// Environment tiles always come from the tool's environment set scenarios.
	for (const FCharacterLightingEnvironmentEntry& Entry : MakeEntriesFromScenarios())
	{
		EnvironmentItems.Add(MakeShared<FCharacterLightingEnvironmentEntry>(Entry));
	}

	RebuildCustomPresetOptions();

	TSharedRef<SVerticalBox> Root = SNew(SVerticalBox);

	Root->AddSlot()
		.AutoHeight()
		.Padding(5.0f, 5.0f, 5.0f, 5.0f)
		[
			BuildEnvironmentGrid()
		];

	Root->AddSlot()
		.AutoHeight()
		.Padding(5.0f, 5.0f, 5.0f, 0.0f)
		[
			BuildCustomPresetCombo()
		];

	Root->AddSlot()
		.AutoHeight()
		.Padding(5.0f, 5.0f, 5.0f, 10.0f)
		[
			BuildCreatePresetButton()
		];

	Root->AddSlot()
		.AutoHeight()
		.Padding(5.0f, 10.0f, 5.0f, 5.0f)
		[
			BuildBackgroundColorRow()
		];

	Root->AddSlot()
		.AutoHeight()
		.Padding(5.0f, 5.0f, 5.0f, 5.0f)
		[
			BuildLightRotationRow()
		];

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(310.0f)
		.Padding(5.0f)
		[
			Root
		]
	];

	// Apply the initial tile selection from the tool's active environment.
	SyncTileSelectionToSelectedId();

	// Observe the tool so changes from any caller are reflected here (selected tile, colour, rotation).
	LightingEnvironment->OnChanged.AddSP(this, &SCharacterLightingEnvironmentToolWidget::RefreshFromTool);
}

TArray<FCharacterLightingEnvironmentEntry> SCharacterLightingEnvironmentToolWidget::MakeEntriesFromScenarios()
{
	TArray<FCharacterLightingEnvironmentEntry> Entries;

	const UCharacterLightingEnvironmentConfig* Set = LightingEnvironment.IsValid() ? LightingEnvironment->GetEnvironmentSet() : nullptr;
	if (!Set || !IsValid(Set))
	{
		return Entries;
	}

	Entries.Reserve(Set->Scenarios.Num());

	for (const FCharacterLightingScenario& Scenario : Set->Scenarios)
	{
		FCharacterLightingEnvironmentEntry Entry;

		// Id is the scenario's stable Name key (what the tool's SetActiveScenario / GetActiveScenario use).
		Entry.Id = Scenario.Name;
		Entry.DisplayName = Scenario.DisplayName.IsEmpty() ? FText::FromName(Scenario.Name) : Scenario.DisplayName;

		if (UTexture2D* Thumbnail = Scenario.Thumbnail.LoadSynchronous())
		{
			TSharedRef<FDeferredCleanupSlateBrush> Brush = FDeferredCleanupSlateBrush::CreateBrush(Thumbnail);
			OwnedThumbnailBrushes.Add(Brush);
			Entry.Thumbnail = Brush->GetSlateBrush();
		}

		Entries.Add(MoveTemp(Entry));
	}

	return Entries;
}

void SCharacterLightingEnvironmentToolWidget::RebuildCustomPresetOptions()
{
	CustomPresetOptions.Reset();

	if (!LightingEnvironment.IsValid())
	{
		return;
	}

	for (const FCharacterLightingScenario& CustomEnvironment : LightingEnvironment->GetCustomLightingEnvironments())
	{
		if (!CustomEnvironment.Level.IsNull())
		{
			CustomPresetOptions.Add(MakeShared<FString>(CustomEnvironment.Name.ToString()));
		}
	}
}

FName SCharacterLightingEnvironmentToolWidget::GetSelectedEnvironmentId() const
{
	// The tool is the source of truth; the selection clears while a custom environment is active.
	if (!LightingEnvironment.IsValid())
	{
		return NAME_None;
	}

	return LightingEnvironment->IsCustomEnvironmentActive() ? NAME_None : LightingEnvironment->GetActiveScenario();
}

void SCharacterLightingEnvironmentToolWidget::SyncTileSelectionToSelectedId()
{
	if (!EnvironmentTileView.IsValid())
	{
		return;
	}

	const FName SelectedId = GetSelectedEnvironmentId();

	TSharedPtr<FCharacterLightingEnvironmentEntry> ItemToSelect;
	for (const TSharedPtr<FCharacterLightingEnvironmentEntry>& Item : EnvironmentItems)
	{
		if (Item.IsValid() && Item->Id == SelectedId)
		{
			ItemToSelect = Item;
			break;
		}
	}

	if (ItemToSelect.IsValid())
	{
		EnvironmentTileView->SetSelection(ItemToSelect, ESelectInfo::Direct);
	}
	else
	{
		EnvironmentTileView->ClearSelection();
	}
}

TSharedRef<SWidget> SCharacterLightingEnvironmentToolWidget::BuildEnvironmentGrid()
{
	return
		SAssignNew(EnvironmentTileView, STileView<TSharedPtr<FCharacterLightingEnvironmentEntry>>)
		.ListItemsSource(&EnvironmentItems)
		.SelectionMode(ESelectionMode::Single)
		.ItemAlignment(EListItemAlignment::EvenlyDistributed)
		.ClearSelectionOnClick(false)
		.OnGenerateTile(this, &SCharacterLightingEnvironmentToolWidget::OnGenerateEnvironmentTile)
		.OnSelectionChanged(this, &SCharacterLightingEnvironmentToolWidget::OnEnvironmentTileSelectionChanged);
}

TSharedRef<SWidget> SCharacterLightingEnvironmentToolWidget::BuildCustomPresetCombo()
{
	return
		SAssignNew(CustomPresetComboBox, SComboBox<TSharedPtr<FString>>)
		.OptionsSource(&CustomPresetOptions)
		.OnGenerateWidget_Lambda([](TSharedPtr<FString> InItem)
		{
			return SNew(STextBlock).Text(FText::FromString(InItem.IsValid() ? *InItem : FString()));
		})
		.OnSelectionChanged_Lambda([this](TSharedPtr<FString> InItem, ESelectInfo::Type InSelectInfo)
		{
			if (InItem.IsValid() && InSelectInfo != ESelectInfo::Direct)
			{
				HandleCustomPresetSelected(*InItem);
			}
		})
		[
			SNew(STextBlock)
			.Text_Lambda([this]()
			{
				const FName ActiveName = LightingEnvironment.IsValid() ? LightingEnvironment->GetActiveCustomEnvironmentName() : NAME_None;
				return ActiveName.IsNone()
					? LOCTEXT("SelectCustomLightPresetText", "Select Custom Light Preset")
					: FText::FromName(ActiveName);
			})
		];
}

TSharedRef<SWidget> SCharacterLightingEnvironmentToolWidget::BuildCreatePresetButton()
{
	return
		SNew(SPositiveActionButton)
		.Icon(FAppStyle::GetBrush("Icons.Plus"))
		.Text(LOCTEXT("CustomLightPresetText", "Custom Light Preset"))
		.ToolTipText(LOCTEXT("CustomLightPresetToolTipText", "Creates a Custom Light Preset Level from the currently selected environment"))
		.OnClicked_Lambda([this]() -> FReply
		{
			HandleCreateCustomPreset();
			return FReply::Handled();
		});
}

TSharedRef<SWidget> SCharacterLightingEnvironmentToolWidget::BuildBackgroundColorRow()
{
	return
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(FMargin(5.0f, 0.0f, 5.0f, 8.0f))
		.AutoHeight()
		[
			// Shown (in place of nothing) when the active environment has no background actor to recolour.
			SNew(SWarningOrErrorBox)
			.MessageStyle(EMessageStyle::Warning)
			.Padding(FMargin(8.0f, 6.0f))
			.IconSize(FVector2D(16.0f, 16.0f))
			.Message(LOCTEXT("BackgroundMissingWarning", "No background actor in this environment."))
			.Visibility_Lambda([this]() -> EVisibility
			{
				return GetHasBackground() ? EVisibility::Collapsed : EVisibility::Visible;
			})
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			// Controls stay visible but are disabled when there's no background actor.
			.IsEnabled(this, &SCharacterLightingEnvironmentToolWidget::GetHasBackground)
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
		.VAlign(VAlign_Center)
		.Padding(5.0f, 5.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("BackgroundColorLabel", "Background Color"))
		]
		+ SHorizontalBox::Slot()
		[
			SAssignNew(BackgroundColorBlock, SColorBlock)
			.Color(this, &SCharacterLightingEnvironmentToolWidget::GetBackgroundColor)
			.OnMouseButtonDown_Lambda([this](const FGeometry& /*MyGeometry*/, const FPointerEvent& MouseEvent) -> FReply
			{
				if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
				{
					return FReply::Unhandled();
				}

				FColorPickerArgs Args;
				Args.bUseAlpha = false;
				Args.bOnlyRefreshOnMouseUp = false;
				Args.bOnlyRefreshOnOk = false;
				Args.InitialColor = GetBackgroundColor();
				// Deliberately leave ParentWidget unset: this menu lives in a transient tool-menu popup that
				// is dismissed when the picker opens, so parenting to it would resolve a window mid-teardown
				// and crash. OpenColorPicker falls back to the active top-level window.
				// The picker outlives this menu (the popup is dismissed when the picker opens), so the callbacks
				// must not depend on `this`. Capture the tool weakly + a shared drag-state by value so the whole
				// interaction collapses to a single committed edit (one undo step): mid-drag → PreviewBackgroundColor
				// (no State write / no commit); on drag end (or a one-shot typed/dropper change) → SetBackgroundColor.
				const TWeakObjectPtr<UCharacterLightingEnvironmentTool> WeakTool = LightingEnvironment;
				const TSharedRef<bool> bDragging = MakeShared<bool>(false);
				const TSharedRef<FLinearColor> LastColor = MakeShared<FLinearColor>(Args.InitialColor);

				Args.OnColorCommitted = FOnLinearColorValueChanged::CreateLambda(
					[WeakTool, bDragging, LastColor](FLinearColor NewColor)
					{
						*LastColor = NewColor;
						if (!WeakTool.IsValid())
						{
							return;
						}

						if (*bDragging)
						{
							// Mid-drag: preview only; the matching OnInteractivePickEnd commits the final value.
							WeakTool->PreviewBackgroundColor(NewColor);
						}
						else
						{
							// One-shot change (typed value, eyedropper, single click): commit as one undo step.
							WeakTool->SetBackgroundColor(NewColor);
						}
					});

				Args.OnInteractivePickBegin = FSimpleDelegate::CreateLambda([bDragging]() { *bDragging = true; });

				Args.OnInteractivePickEnd = FSimpleDelegate::CreateLambda(
					[WeakTool, bDragging, LastColor]()
					{
						*bDragging = false;
						if (WeakTool.IsValid())
						{
							// Commit the whole drag as a single undoable edit.
							WeakTool->SetBackgroundColor(*LastColor);
						}
					});

				OpenColorPicker(Args);

				return FReply::Handled();
			})
			.AlphaDisplayMode(EColorBlockAlphaDisplayMode::Ignore)
			.CornerRadius(FVector4(2.0f, 2.0f, 2.0f, 2.0f))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SResetToDefaultPropertyEditor, nullptr)
			.CustomResetToDefault(FResetToDefaultOverride::Create(
				TAttribute<bool>::CreateLambda([this]()
				{
					return !GetBackgroundColor().Equals(DefaultBackgroundColor);
				}),
				FSimpleDelegate::CreateSP(this, &SCharacterLightingEnvironmentToolWidget::HandleResetBackgroundColor)))
		]
		];
}

TSharedRef<SWidget> SCharacterLightingEnvironmentToolWidget::BuildLightRotationRow()
{
	return
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(5.0f, 2.0f)
		.AutoHeight()
		[
			// Shown (in place of nothing) when the active environment has no light-rig actor to rotate.
			SNew(SWarningOrErrorBox)
			.MessageStyle(EMessageStyle::Warning)
			.Padding(FMargin(8.0f, 6.0f))
			.IconSize(FVector2D(16.0f, 16.0f))
			.Message(LOCTEXT("LightRigMissingWarning", "No light rig actor in this environment."))
			.Visibility_Lambda([this]() -> EVisibility
			{
				return GetHasLightRig() ? EVisibility::Collapsed : EVisibility::Visible;
			})
		]
		+ SVerticalBox::Slot()
		.Padding(5.0f, 5.0f)
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("LightRigRotationLabel", "Light Rig Rotation"))
			.IsEnabled(this, &SCharacterLightingEnvironmentToolWidget::GetHasLightRig)
		]
		+ SVerticalBox::Slot()
		.Padding(0.0f, 5.0f)
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SAssignNew(LightRotationEntryBox, SNumericEntryBox<float>)
				.IsEnabled(this, &SCharacterLightingEnvironmentToolWidget::GetHasLightRig)
				.AllowSpin(true)
				.MinValue(MinLightRotation)
				.MaxValue(MaxLightRotation)
				.MinSliderValue(MinLightRotation)
				.MaxSliderValue(MaxLightRotation)
				.MaxFractionalDigits(2)
				.PreventThrottling(true)
				.Value_Lambda([this]() -> TOptional<float>
				{
					return GetLightRotation();
				})
				// Live drag previews on the actors only (no State write / no commit per frame)...
				.OnValueChanged_Lambda([this](float NewValue) { HandlePreviewLightRotation(NewValue); })
				// ...then commit once as a single undoable edit when the drag/text entry ends.
				.OnValueCommitted_Lambda([this](float NewValue, ETextCommit::Type /*CommitType*/) { HandleLightRotationChanged(NewValue); })
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SResetToDefaultPropertyEditor, nullptr)
				.CustomResetToDefault(FResetToDefaultOverride::Create(
					TAttribute<bool>::CreateLambda([this]()
					{
						return !FMath::IsNearlyEqual(GetLightRotation(), DefaultLightRotation);
					}),
					FSimpleDelegate::CreateSP(this, &SCharacterLightingEnvironmentToolWidget::HandleResetLightRotation)))
			]
		];
}

TSharedRef<ITableRow> SCharacterLightingEnvironmentToolWidget::OnGenerateEnvironmentTile(TSharedPtr<FCharacterLightingEnvironmentEntry> InItem, const TSharedRef<STableViewBase>& InOwnerTable)
{
	const FSlateBrush* Brush = InItem.IsValid() ? InItem->Thumbnail : nullptr;
	const FText Tooltip = InItem.IsValid() ? InItem->DisplayName : FText::GetEmpty();

	return
		SNew(STableRow<TSharedPtr<FCharacterLightingEnvironmentEntry>>, InOwnerTable)
		.Padding(4.0f)
		[
			SNew(SImage)
			.Image(Brush)
			.ToolTipText(Tooltip)
		];
}

void SCharacterLightingEnvironmentToolWidget::OnEnvironmentTileSelectionChanged(TSharedPtr<FCharacterLightingEnvironmentEntry> InItem, ESelectInfo::Type InSelectInfo)
{
	// ESelectInfo::Direct means the change came from code (SetSelection for the initial value); only react to user clicks.
	if (InItem.IsValid() && InSelectInfo != ESelectInfo::Direct)
	{
		HandleEnvironmentSelected(InItem->Id);
	}
}

void SCharacterLightingEnvironmentToolWidget::HandleEnvironmentSelected(FName InId)
{
	if (!LightingEnvironment.IsValid())
	{
		return;
	}

	LightingEnvironment->SetActiveScenario(InId);
}

void SCharacterLightingEnvironmentToolWidget::HandleCustomPresetSelected(const FString& InName)
{
	if (!LightingEnvironment.IsValid())
	{
		return;
	}

	// Loads the custom environment; the tool broadcasts OnChanged, which repaints and re-syncs the widget.
	LightingEnvironment->SetActiveCustomEnvironmentByName(FName(*InName));
}

/** Duplicates SourceLevel into a user-chosen asset (Save dialog seeded with DefaultPackageName). Returns the new level (null if cancelled/failed). */
static TSoftObjectPtr<UWorld> CreateCustomLightingEnvironmentLevel(const FSoftObjectPath& SourceLevel, const FString& DefaultPackageName)
{
	if (SourceLevel.IsNull())
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Cannot create a custom light preset: no active environment to duplicate.");
		return nullptr;
	}

	IAssetTools& AssetTools = IAssetTools::Get();

	// Seed the dialog with the caller-supplied default; Disallow makes it warn on a name clash.
	FSaveAssetDialogConfig SaveAssetDialogConfig;
	SaveAssetDialogConfig.DefaultPath = FPackageName::GetLongPackagePath(DefaultPackageName);
	SaveAssetDialogConfig.DefaultAssetName = FPackageName::GetShortName(DefaultPackageName);
	SaveAssetDialogConfig.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::Disallow;
	SaveAssetDialogConfig.DialogTitleOverride = LOCTEXT("SaveCustomLightPresetTitle", "Save Custom Light Preset");

	const FString AssetPathAndName = IContentBrowserSingleton::Get().CreateModalSaveAssetDialog(SaveAssetDialogConfig);
	if (AssetPathAndName.IsEmpty())
	{
		return nullptr; // user cancelled
	}

	const FString NewAssetName = FPackageName::ObjectPathToPathWithinPackage(AssetPathAndName);
	const FString NewAssetDir = FPackageName::GetLongPackagePath(AssetPathAndName);

	UObject* SourceAsset = LoadObject<UWorld>(nullptr, *SourceLevel.ToString());
	if (!IsValid(SourceAsset))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Failed to load level '%ls' to duplicate the custom light preset from.", *SourceLevel.ToString());
		return nullptr;
	}

	UObject* DuplicatedAsset = AssetTools.DuplicateAsset(NewAssetName, NewAssetDir, SourceAsset);
	if (!IsValid(DuplicatedAsset))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Failed to duplicate '%ls' into a custom light preset.", *SourceLevel.ToString());
		return nullptr;
	}

	// Save the duplicate so it resolves when streamed later (DuplicateAsset only auto-saves under revision control).
	const bool bOnlyDirty = false;
	if (!UEditorLoadingAndSavingUtils::SavePackages({ DuplicatedAsset->GetPackage() }, bOnlyDirty))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Failed to save the custom light preset '%ls' to disk.", *DuplicatedAsset->GetName());
		return nullptr;
	}

	GEditor->SyncBrowserToObject(DuplicatedAsset);

	return Cast<UWorld>(DuplicatedAsset);
}

void SCharacterLightingEnvironmentToolWidget::HandleCreateCustomPreset()
{
	if (!OnCreateCustomPresetDelegate.IsBound() || !LightingEnvironment.IsValid())
	{
		return;
	}

	const FSoftObjectPath SourceLevel = LightingEnvironment->GetActiveEnvironmentLevel();

	// The host returns the default package name (path + name) seeding the Save dialog; empty aborts.
	const FString DefaultPackageName = OnCreateCustomPresetDelegate.Execute(SourceLevel);
	if (DefaultPackageName.IsEmpty())
	{
		return;
	}

	const TSoftObjectPtr<UWorld> NewLevel = CreateCustomLightingEnvironmentLevel(SourceLevel, DefaultPackageName);
	if (NewLevel.IsNull())
	{
		return; // cancelled or failed
	}

	FCharacterLightingScenario NewEnvironment;
	NewEnvironment.Name = FName(*NewLevel.GetAssetName());
	NewEnvironment.Level = NewLevel;

	LightingEnvironment->AddCustomLightingEnvironment(NewEnvironment);
	LightingEnvironment->SetActiveCustomEnvironmentByName(NewEnvironment.Name);
}

void SCharacterLightingEnvironmentToolWidget::HandleBackgroundColorChanged(FLinearColor InColor)
{
	if (!LightingEnvironment.IsValid())
	{
		return;
	}

	LightingEnvironment->SetBackgroundColor(InColor);
}

void SCharacterLightingEnvironmentToolWidget::HandleResetBackgroundColor()
{
	HandleBackgroundColorChanged(DefaultBackgroundColor);
}

void SCharacterLightingEnvironmentToolWidget::HandlePreviewLightRotation(float InRotation)
{
	// Live drag: preview on the actors only and hold the in-flight value for the slider to display, since the
	// tool's State isn't written until commit. SetLightRigRotation on commit collapses the drag to one undo step.
	if (!LightingEnvironment.IsValid())
	{
		return;
	}

	PreviewLightRotation = InRotation;
	LightingEnvironment->PreviewLightRigRotation(InRotation);
}

void SCharacterLightingEnvironmentToolWidget::HandleLightRotationChanged(float InRotation)
{
	if (!LightingEnvironment.IsValid())
	{
		return;
	}

	// Commit: write State (one undoable edit) and drop the in-flight value so the slider polls the tool again.
	PreviewLightRotation.Reset();
	LightingEnvironment->SetLightRigRotation(InRotation);
}

void SCharacterLightingEnvironmentToolWidget::HandleResetLightRotation()
{
	HandleLightRotationChanged(DefaultLightRotation);
}

void SCharacterLightingEnvironmentToolWidget::RefreshFromTool(FConstStructView Payload)
{
	// Re-sync the tile selection to the tool's active scenario (cleared when a custom environment is active).
	SyncTileSelectionToSelectedId();

	// Rebuild the custom-preset list (it changes when presets are added/removed) and refresh the combo.
	RebuildCustomPresetOptions();
	if (CustomPresetComboBox.IsValid())
	{
		CustomPresetComboBox->RefreshOptions();
	}

	// The rotation box and colour swatch read cached slate attributes (re-evaluated on a prepass, not on a
	// parent paint), so invalidate them directly to re-pull the tool's values after a programmatic change such
	// as an undo/redo while the menu is open. The box needs a Layout invalidation to force the prepass.
	if (LightRotationEntryBox.IsValid())
	{
		LightRotationEntryBox->Invalidate(EInvalidateWidgetReason::Layout);
	}
	if (BackgroundColorBlock.IsValid())
	{
		BackgroundColorBlock->Invalidate(EInvalidateWidgetReason::Paint);
	}

	// The visibility lambdas poll the tool every paint, so a repaint reflects them.
	Invalidate(EInvalidateWidgetReason::Paint);
}

FLinearColor SCharacterLightingEnvironmentToolWidget::GetBackgroundColor() const
{
	if (!LightingEnvironment.IsValid())
	{
		return DefaultBackgroundColor;
	}

	return LightingEnvironment->GetBackgroundColor();
}

float SCharacterLightingEnvironmentToolWidget::GetLightRotation() const
{
	// While dragging, show the in-flight preview value (State isn't written until commit); otherwise the tool's value.
	if (!LightingEnvironment.IsValid())
	{
		return PreviewLightRotation.Get(DefaultLightRotation);
	}

	return PreviewLightRotation.Get(LightingEnvironment->GetLightRigRotation());
}

bool SCharacterLightingEnvironmentToolWidget::GetHasBackground() const
{
	if (!LightingEnvironment.IsValid())
	{
		return false;
	}

	return LightingEnvironment->HasBackground();
}

bool SCharacterLightingEnvironmentToolWidget::GetHasLightRig() const
{
	if (!LightingEnvironment.IsValid())
	{
		return false;
	}

	return LightingEnvironment->HasLightRig();
}

#undef LOCTEXT_NAMESPACE
