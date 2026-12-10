// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SLevelPrefabParentPickerDialog.h"

#include "AssetRegistry/AssetData.h"
#include "ClassAccess/ClassAccessValidator.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/Blueprint.h"
#include "EntityPrefab.h"
#include "SEntityPrefabPickerDialog.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "SPrimaryButton.h"

#define LOCTEXT_NAMESPACE "LevelPrefabParentPickerDialog"

void SLevelPrefabParentPickerDialog::Construct(const FArguments& InArgs)
{
	WeakParentWindow = InArgs._ParentWindow;
	DestinationPath = InArgs._DestinationPath;
	AllEntries = InArgs._LevelPrefabs;
	ApplySearchFilter();

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
		[
			SNew(SBox)
			.MinDesiredWidth(500.0f)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SExpandableArea)
					.BorderImage(FStyleDefaults::GetNoBrush())
					.BodyBorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
					.HeaderPadding(FMargin(5.0f, 3.0f))
					.AllowAnimatedTransition(false)
					.InitiallyCollapsed(false)
					.HeaderContent()
					[
						SNew(STextBlock)
						.Text(LOCTEXT("NewHeader", "New"))
						.TextStyle(FAppStyle::Get(), "ButtonText")
						.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
						.TransformPolicy(ETextTransformPolicy::ToUpper)
					]
					.BodyContent()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.OnClicked(this, &SLevelPrefabParentPickerDialog::OnCreatePlainClicked)
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(4.f, 4.f)
								[
									SNew(SImage)
									.Image(FAppStyle::GetBrush("Icons.PlusCircle"))
									.DesiredSizeOverride(FVector2D(16.f, 16.f))
								]
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(4.f, 4.f)
								[
									SNew(STextBlock)
									.Text(LOCTEXT("NewLevelPrefab", "New level prefab"))
									.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
								]
							]
						]
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						.VAlign(VAlign_Center)
						.Padding(8.f, 4.f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("NewLevelPrefabDesc", "Create a level prefab with no parent prefab"))
							.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						]
					]
				]

				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				.Padding(0.f, 4.f, 0.f, 0.f)
				[
					SNew(SExpandableArea)
					.BorderImage(FStyleDefaults::GetNoBrush())
					.BodyBorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
					.HeaderPadding(FMargin(5.0f, 3.0f))
					.AllowAnimatedTransition(false)
					.InitiallyCollapsed(false)
					.HeaderContent()
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ParentHeader", "Derive from a level prefab"))
						.TextStyle(FAppStyle::Get(), "ButtonText")
						.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
						.TransformPolicy(ETextTransformPolicy::ToUpper)
					]
					.BodyContent()
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						.Padding(4.f)
						[
							SAssignNew(SearchBox, SSearchBox)
							.HintText(LOCTEXT("SearchHint", "Search"))
							.OnTextChanged(this, &SLevelPrefabParentPickerDialog::OnSearchTextChanged)
						]
						+ SVerticalBox::Slot()
						.FillHeight(1.f)
						[
							SAssignNew(ListView, SListView<FLevelPrefabEntryPtr>)
							.SelectionMode(ESelectionMode::Single)
							.ListItemsSource(&FilteredEntries)
							.OnGenerateRow(this, &SLevelPrefabParentPickerDialog::GenerateRow)
							.OnSelectionChanged(this, &SLevelPrefabParentPickerDialog::OnSelectionChanged)
							.OnMouseButtonDoubleClick(this, &SLevelPrefabParentPickerDialog::OnDoubleClick)
						]
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Right)
				.Padding(8.f)
				[
					SNew(SUniformGridPanel)
					.SlotPadding(FAppStyle::GetMargin("StandardDialog.SlotPadding"))
					+ SUniformGridPanel::Slot(0, 0)
					[
						SNew(SPrimaryButton)
						.Text(LOCTEXT("SelectButton", "Select"))
						.Visibility(this, &SLevelPrefabParentPickerDialog::GetSelectButtonVisibility)
						.OnClicked(this, &SLevelPrefabParentPickerDialog::OnConfirmClicked)
					]
					+ SUniformGridPanel::Slot(1, 0)
					[
						SNew(SButton)
						.Text(LOCTEXT("CancelButton", "Cancel"))
						.HAlign(HAlign_Center)
						.OnClicked(this, &SLevelPrefabParentPickerDialog::OnCancelClicked)
					]
				]
			]
		]
	];

	if (const TSharedPtr<SWindow> Window = WeakParentWindow.Pin())
	{
		Window->SetWidgetToFocusOnActivate(SearchBox);
	}
}

TArray<FLevelPrefabEntryPtr> SLevelPrefabParentPickerDialog::GatherParentCandidates(const FString& InDestinationPath)
{
	using namespace UE::EntityEditor;

	TArray<FLevelPrefabEntryPtr> Candidates;

	// Nothing is listed for a folder that can't be checked, e.g. one whose project hasn't built its Verse code.
	TValueOrError<FClassAccessValidator, UE::UnifiedError::FError> ModuleValidator = FClassAccessValidator::ForModule(InDestinationPath);
	if (ModuleValidator.HasError())
	{
		return Candidates;
	}

	const FClassAccessValidator SubclassValidator = ModuleValidator.StealValue()
		.WithAssetReferenceValidator(FAssetReferenceValidator::ForNewAsset(InDestinationPath, UEntityPrefab::StaticClass()->GetClassPathName()));

	TArray<UE::SceneGraphEditorUIUtil::FLevelPrefabEntry> Entries = UE::SceneGraphEditorUIUtil::GatherLevelPrefabs([&SubclassValidator](const FAssetData& PrefabAsset)
	{
		// Only a loaded class can be checked by the Verse access rules; one still on disk is checked again when picked.
		const UBlueprint* LoadedBlueprint = Cast<UBlueprint>(PrefabAsset.FastGetAsset(/*bLoad=*/ false));
		const UClass* LoadedClass = LoadedBlueprint ? LoadedBlueprint->GeneratedClass.Get() : nullptr;
		const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> Access = LoadedClass
			? SubclassValidator.GetClassAccess(LoadedClass, EClassAccessVerb::Inherit)
			: SubclassValidator.GetUnloadedClassAccess(PrefabAsset.ToSoftObjectPath());
		return Access.HasValue() && Access.GetValue().IsAllowed();
	});

	Candidates.Reserve(Entries.Num());
	for (UE::SceneGraphEditorUIUtil::FLevelPrefabEntry& Entry : Entries)
	{
		Candidates.Add(MakeShared<UE::SceneGraphEditorUIUtil::FLevelPrefabEntry>(MoveTemp(Entry)));
	}
	return Candidates;
}

void SLevelPrefabParentPickerDialog::OnSearchTextChanged(const FText& InSearchText)
{
	CurrentSearchString = InSearchText.ToString();
	ApplySearchFilter();

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

void SLevelPrefabParentPickerDialog::ApplySearchFilter()
{
	FilteredEntries.Reset();
	for (const FLevelPrefabEntryPtr& Entry : AllEntries)
	{
		if (CurrentSearchString.IsEmpty() || Entry->DisplayName.ToString().Contains(CurrentSearchString, ESearchCase::IgnoreCase))
		{
			FilteredEntries.Add(Entry);
		}
	}
}

TSharedRef<ITableRow> SLevelPrefabParentPickerDialog::GenerateRow(FLevelPrefabEntryPtr Entry, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<FLevelPrefabEntryPtr>, OwnerTable)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(Entry->Icon.GetIcon())
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.Padding(4.f, 2.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Entry->DisplayName)
			]
		];
}

void SLevelPrefabParentPickerDialog::OnSelectionChanged(FLevelPrefabEntryPtr Entry, ESelectInfo::Type SelectInfo)
{
	SelectedEntry = Entry;
}

void SLevelPrefabParentPickerDialog::OnDoubleClick(FLevelPrefabEntryPtr Entry)
{
	if (Entry.IsValid())
	{
		ConfirmEntry(Entry);
	}
}

void SLevelPrefabParentPickerDialog::ConfirmEntry(const FLevelPrefabEntryPtr& Entry)
{
	const UBlueprint* Blueprint = Cast<UBlueprint>(Entry->AssetPath.TryLoad());
	UClass* EntryClass = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
	if (!EntryClass)
	{
		UE::SceneGraphEditorUIUtil::ShowFailureNotification(FText::Format(
			LOCTEXT("ParentLoadFailed", "The level prefab '{0}' could not be loaded."), Entry->DisplayName));
		return;
	}
	if (!UE::EntityPrefabEditor::Private::CanCreatePrefabOf(DestinationPath, EntryClass))
	{
		return;
	}

	ChosenClass = EntryClass;
	bPressedOk = true;
	CloseWindow();
}

void SLevelPrefabParentPickerDialog::CloseWindow()
{
	if (const TSharedPtr<SWindow> Window = WeakParentWindow.Pin())
	{
		Window->RequestDestroyWindow();
	}
}

FReply SLevelPrefabParentPickerDialog::OnCreatePlainClicked()
{
	ChosenClass = nullptr;
	bPressedOk = true;
	CloseWindow();
	return FReply::Handled();
}

FReply SLevelPrefabParentPickerDialog::OnCancelClicked()
{
	ChosenClass = nullptr;
	bPressedOk = false;
	CloseWindow();
	return FReply::Handled();
}

FReply SLevelPrefabParentPickerDialog::OnConfirmClicked()
{
	if (SelectedEntry.IsValid())
	{
		ConfirmEntry(SelectedEntry);
	}
	return FReply::Handled();
}

EVisibility SLevelPrefabParentPickerDialog::GetSelectButtonVisibility() const
{
	return SelectedEntry.IsValid() ? EVisibility::Visible : EVisibility::Hidden;
}

bool SLevelPrefabParentPickerDialog::PickParent(const FString& InDestinationPath, TArray<FLevelPrefabEntryPtr> InLevelPrefabs, UClass*& OutChosenClass)
{
	const TSharedRef<SWindow> PickerWindow = SNew(SWindow)
		.Title(LOCTEXT("PickerWindowTitle", "Create Level Prefab"))
		.SizingRule(ESizingRule::UserSized)
		.ClientSize(FVector2f(500.f, 600.f))
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	const TSharedRef<SLevelPrefabParentPickerDialog> PickerDialog = SNew(SLevelPrefabParentPickerDialog)
		.ParentWindow(PickerWindow)
		.DestinationPath(InDestinationPath)
		.LevelPrefabs(MoveTemp(InLevelPrefabs));

	PickerWindow->SetContent(PickerDialog);

	GEditor->EditorAddModalWindow(PickerWindow);

	OutChosenClass = PickerDialog->bPressedOk ? PickerDialog->ChosenClass : nullptr;
	return PickerDialog->bPressedOk;
}

#undef LOCTEXT_NAMESPACE
