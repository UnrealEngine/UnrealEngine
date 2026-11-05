// Copyright Epic Games, Inc. All Rights Reserved.

#include "SEntityPrefabPickerDialog.h"

#include "SVerseClassCombo.h"
#include "ClassAccess/ClassAccessValidator.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTypeRegistry.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Views/STreeView.h"
#include "SPrimaryButton.h"
#include "EntityEditorModule.h"

#define LOCTEXT_NAMESPACE "EntityPrefabPickerDialog"

/** Tree item that can be either a category header ("Entity"/"Prefab") or a leaf class entry. */
struct FEntityPrefabTreeItem
{
	/** Display name */
	FString DisplayName;

	/** If this is a leaf item, the class entry. Null for category headers. */
	FVerseClassComboEntryPtr ClassEntry;

	/** Children (only populated for category headers). */
	TArray<FEntityPrefabTreeItemPtr> Children;

	/** Filtered children (subset of Children matching search). */
	TArray<FEntityPrefabTreeItemPtr> FilteredChildren;

	bool IsCategory() const { return !ClassEntry.IsValid(); }

	static FEntityPrefabTreeItemPtr MakeCategory(const FString& InName)
	{
		FEntityPrefabTreeItemPtr Item = MakeShared<FEntityPrefabTreeItem>();
		Item->DisplayName = InName;
		return Item;
	}

	static FEntityPrefabTreeItemPtr MakeClassItem(const FVerseClassComboEntryPtr& InEntry)
	{
		FEntityPrefabTreeItemPtr Item = MakeShared<FEntityPrefabTreeItem>();
		Item->ClassEntry = InEntry;
		Item->DisplayName = UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(InEntry->GetFullClassName(), InEntry->GetVerseClass()).ToString();
		return Item;
	}
};



namespace UE::EntityPrefabEditor::Private
{
	// Whether a prefab in DestinationPath can derive from Class, telling the user why not. An entry still on disk when the list was built was
	// only checked by the asset reference rules, so the loaded class is checked again here.
	static bool CanCreatePrefabOf(const FString& DestinationPath, const UClass* Class)
	{
		using namespace UE::EntityEditor;

		TValueOrError<FClassAccessValidator, UE::UnifiedError::FError> ModuleValidator = FClassAccessValidator::ForModule(DestinationPath);
		if (ModuleValidator.HasError())
		{
			UE::SceneGraphEditorUIUtil::ShowFailureNotification(ModuleValidator.GetError().CreateErrorMessage());
			return false;
		}

		const FClassAccessValidator Validator = ModuleValidator.StealValue()
			.WithAssetReferenceValidator(FAssetReferenceValidator::ForNewAsset(DestinationPath, UEntityPrefab::StaticClass()->GetClassPathName()));
		const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> Access = Validator.GetClassAccess(Class, EClassAccessVerb::Inherit);
		if (Access.HasValue() && Access.GetValue().IsAllowed())
		{
			return true;
		}

		UE::SceneGraphEditorUIUtil::ShowFailureNotification(FText::Format(LOCTEXT("PrefabParentRefused", "A prefab of '{0}' can't be created here: {1}"),
			UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(Class), Validator.DescribeDenial(Access)));
		return false;
	}
}

void SEntityPrefabPickerDialog::Construct(const FArguments& InArgs)
{
	WeakParentWindow = InArgs._ParentWindow;
	DestinationPath = InArgs._DestinationPath;
	bPressedOk = false;
	bCreateEmpty = false;
	ChosenClass = nullptr;

	RebuildClassTree();

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
		[
			SNew(SBox)
			.MinDesiredWidth(500.0f)
			[
				SNew(SVerticalBox)

				// --- "New" section ---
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
							.OnClicked(this, &SEntityPrefabPickerDialog::OnCreateEmptyPrefabClicked)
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
									.Text(LOCTEXT("NewPrefab", "New prefab"))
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
							.Text(LOCTEXT("NewPrefabDesc", "Create a new Entity Prefab Definition"))
							.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						]
					]
				]

				// --- "All Entity / Prefab classes" section ---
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
						.Text(LOCTEXT("AllClassesHeader", "All Entity / Prefab classes"))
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
							.OnTextChanged(this, &SEntityPrefabPickerDialog::OnSearchTextChanged)
						]
						+ SVerticalBox::Slot()
						.FillHeight(1.f)
						[
							SAssignNew(TreeView, STreeView<FEntityPrefabTreeItemPtr>)
							.SelectionMode(ESelectionMode::Single)
							.TreeItemsSource(&RootItems)
							.OnGenerateRow(this, &SEntityPrefabPickerDialog::GenerateTreeRow)
							.OnGetChildren(this, &SEntityPrefabPickerDialog::GetTreeChildren)
							.OnSelectionChanged(this, &SEntityPrefabPickerDialog::OnTreeSelectionChanged)
							.OnMouseButtonDoubleClick(this, &SEntityPrefabPickerDialog::OnTreeDoubleClick)
						]
					]
				]

				// --- Select / Cancel buttons ---
				+SVerticalBox::Slot()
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
						.Visibility(this, &SEntityPrefabPickerDialog::GetSelectButtonVisibility)
						.OnClicked(this, &SEntityPrefabPickerDialog::OnConfirmClicked)
					]
					+ SUniformGridPanel::Slot(1, 0)
					[
						SNew(SButton)
						.Text(LOCTEXT("CancelButton", "Cancel"))
						.HAlign(HAlign_Center)
						.OnClicked(this, &SEntityPrefabPickerDialog::OnCancelClicked)
					]
				]
			]
		]
	];

	// Expand both category nodes by default
	if (EntityCategory.IsValid())
	{
		TreeView->SetItemExpansion(EntityCategory, true);
	}
	if (PrefabCategory.IsValid())
	{
		TreeView->SetItemExpansion(PrefabCategory, true);
	}

	if (const TSharedPtr<SWindow> Window = WeakParentWindow.Pin())
	{
		Window->SetWidgetToFocusOnActivate(SearchBox);
	}
}

void SEntityPrefabPickerDialog::RebuildClassTree()
{
	using namespace UE::EntityEditor;

	EntityCategory = FEntityPrefabTreeItem::MakeCategory(TEXT("Entity"));
	PrefabCategory = FEntityPrefabTreeItem::MakeCategory(TEXT("Prefab"));

	TArray<FVerseClassComboEntryPtr>* VerseClassList = nullptr;
	FEntityTypeRegistry& Registry = FEntityTypeRegistry::Get();
	Registry.SubscribeToVerseClassList(VerseClassList);

	// Nothing is listed for a folder that can't be checked, e.g. one whose project hasn't built its Verse code.
	TValueOrError<FClassAccessValidator, UE::UnifiedError::FError> ModuleValidator = FClassAccessValidator::ForModule(DestinationPath);
	if (VerseClassList && ModuleValidator.HasValue())
	{
		FEntityEditorModule& EntityEditorModule = FModuleManager::GetModuleChecked<FEntityEditorModule>("EntityEditor");
		const bool bShouldFilterEpicInternalConstructorClasses = EntityEditorModule.ShouldFilterEpicInternalConstructorClasses();

		const FClassAccessValidator SubclassValidator = ModuleValidator.StealValue()
			.WithAssetReferenceValidator(FAssetReferenceValidator::ForNewAsset(DestinationPath, UEntityPrefab::StaticClass()->GetClassPathName()));

		for (const FVerseClassComboEntryPtr& Entry : *VerseClassList)
		{
			if (!Entry->IsClass())
			{
				continue;
			}
			if (Entry->GetVerseClassCreateAction() == EVerseClassCreateAction::CreateNewVerseClass)
			{
				continue;
			}

			UClass* const EntryClass = Entry->GetVerseClass();

			// Hide classes whose constructor is epic_internal when filtering is enabled.
			if (bShouldFilterEpicInternalConstructorClasses)
			{
				if (const UVerseClass* const VerseClass = Cast<UVerseClass>(EntryClass))
				{
					if (VerseClass->IsConstructorEpicInternal() && !EntityEditorModule.IsClassExemptFromInternalFilters(VerseClass))
					{
						continue;
					}
				}
			}

			// Hide classes the destination can't reference (private assets), or can't inherit from per the Verse access rules (e.g. <final>), since a prefab subclasses the class it is created from
			const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> EntryAccess = EntryClass != nullptr
				? SubclassValidator.GetClassAccess(EntryClass, EClassAccessVerb::Inherit)
				: SubclassValidator.GetUnloadedClassAccess(Entry->GetVerseClassPath());
			if (EntryAccess.HasError() || !EntryAccess.GetValue().IsAllowed())
			{
				continue;
			}

			bool bIsPrefab = false;
			if (Entry->GetHeadingText() == TEXT("Prefabs"))
			{
				bIsPrefab = true;
			}
			else if (EntryClass)
			{
				bIsPrefab = UE::SceneGraphUtil::GetPrefabType(EntryClass) != UE::SceneGraphUtil::EPrefabType::NotPrefab;
			}

			const FEntityPrefabTreeItemPtr LeafItem = FEntityPrefabTreeItem::MakeClassItem(Entry);

			if (bIsPrefab)
			{
				PrefabCategory->Children.Add(LeafItem);
			}
			else
			{
				EntityCategory->Children.Add(LeafItem);
			}
		}
	}

	RootItems.Empty();
	RootItems.Add(EntityCategory);
	RootItems.Add(PrefabCategory);

	ApplySearchFilter();
}

void SEntityPrefabPickerDialog::OnSearchTextChanged(const FText& InSearchText)
{
	CurrentSearchString = InSearchText.ToString();
	ApplySearchFilter();

	if (TreeView.IsValid())
	{
		// Re-expand categories after filtering
		TreeView->SetItemExpansion(EntityCategory, true);
		TreeView->SetItemExpansion(PrefabCategory, true);
		TreeView->RequestTreeRefresh();
	}
}

void SEntityPrefabPickerDialog::ApplySearchFilter()
{
	for (const FEntityPrefabTreeItemPtr& Category : RootItems)
	{
		Category->FilteredChildren.Empty();
		for (const FEntityPrefabTreeItemPtr& Child : Category->Children)
		{
			if (CurrentSearchString.IsEmpty() || Child->DisplayName.Contains(CurrentSearchString, ESearchCase::IgnoreCase))
			{
				Category->FilteredChildren.Add(Child);
			}
		}
	}
}

TSharedRef<ITableRow> SEntityPrefabPickerDialog::GenerateTreeRow(FEntityPrefabTreeItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	if (Item->IsCategory())
	{
		// Category header row (bold, with entity icon)
		return SNew(STableRow<FEntityPrefabTreeItemPtr>, OwnerTable)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 2.f)
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(FSlateIconFinder::FindIconForClass(verse::entity::StaticClass()).GetIcon())
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.Padding(4.f, 2.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Item->DisplayName))
				.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
			]
		];
	}

	// Leaf class row
	const FVerseClassComboEntryPtr& ComboEntry = Item->ClassEntry;

	const FSlateIcon Icon = FSlateIconFinder::FindIconForClass(
		ComboEntry->GetIconOverrideBrushName() == NAME_None ? ComboEntry->GetIconClass() : nullptr,
		ComboEntry->GetIconOverrideBrushName());

	return SNew(STableRow<FEntityPrefabTreeItemPtr>, OwnerTable)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(Icon.GetIcon())
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.Padding(4.f, 2.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Item->DisplayName))
			]
		];
}

void SEntityPrefabPickerDialog::GetTreeChildren(FEntityPrefabTreeItemPtr Item, TArray<FEntityPrefabTreeItemPtr>& OutChildren)
{
	if (Item->IsCategory())
	{
		OutChildren = Item->FilteredChildren;
	}
}

void SEntityPrefabPickerDialog::OnTreeSelectionChanged(FEntityPrefabTreeItemPtr Item, ESelectInfo::Type SelectInfo)
{
	if (Item.IsValid() && !Item->IsCategory() && Item->ClassEntry.IsValid())
	{
		SelectedEntry = Item->ClassEntry;
	}
	else
	{
		SelectedEntry = nullptr;
	}
}

void SEntityPrefabPickerDialog::OnTreeDoubleClick(FEntityPrefabTreeItemPtr Item)
{
	if (Item.IsValid() && !Item->IsCategory() && Item->ClassEntry.IsValid())
	{
		SelectedEntry = Item->ClassEntry;
		ChosenClass = SelectedEntry->LoadVerseClass();
		if (!UE::EntityPrefabEditor::Private::CanCreatePrefabOf(DestinationPath, ChosenClass))
		{
			ChosenClass = nullptr;
			return;
		}
		bPressedOk = true;

		if (const TSharedPtr<SWindow> Window = WeakParentWindow.Pin())
		{
			Window->RequestDestroyWindow();
		}
	}
}

FReply SEntityPrefabPickerDialog::OnCreateEmptyPrefabClicked()
{
	bCreateEmpty = true;
	bPressedOk = true;
	ChosenClass = nullptr;

	if (const TSharedPtr<SWindow> Window = WeakParentWindow.Pin())
	{
		Window->RequestDestroyWindow();
	}
	return FReply::Handled();
}

FReply SEntityPrefabPickerDialog::OnCancelClicked()
{
	bPressedOk = false;
	ChosenClass = nullptr;

	if (const TSharedPtr<SWindow> Window = WeakParentWindow.Pin())
	{
		Window->RequestDestroyWindow();
	}
	return FReply::Handled();
}

FReply SEntityPrefabPickerDialog::OnConfirmClicked()
{
	if (SelectedEntry.IsValid())
	{
		ChosenClass = SelectedEntry->LoadVerseClass();
		if (!UE::EntityPrefabEditor::Private::CanCreatePrefabOf(DestinationPath, ChosenClass))
		{
			ChosenClass = nullptr;
			return FReply::Handled();
		}
	}
	bPressedOk = true;

	if (const TSharedPtr<SWindow> Window = WeakParentWindow.Pin())
	{
		Window->RequestDestroyWindow();
	}
	return FReply::Handled();
}

EVisibility SEntityPrefabPickerDialog::GetSelectButtonVisibility() const
{
	return SelectedEntry.IsValid() ? EVisibility::Visible : EVisibility::Hidden;
}

bool SEntityPrefabPickerDialog::PickEntityOrPrefab(const FString& InDestinationPath, UClass*& OutChosenClass, bool& bOutCreateEmpty)
{
	const TSharedRef<SWindow> PickerWindow = SNew(SWindow)
		.Title(LOCTEXT("PickerWindowTitle", "Create Entity Prefab Definition"))
		.SizingRule(ESizingRule::UserSized)
		.ClientSize(FVector2D(500.f, 600.f))
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	const TSharedRef<SEntityPrefabPickerDialog> PickerDialog = SNew(SEntityPrefabPickerDialog)
		.ParentWindow(PickerWindow)
		.DestinationPath(InDestinationPath);

	PickerWindow->SetContent(PickerDialog);

	GEditor->EditorAddModalWindow(PickerWindow);

	if (PickerDialog->bPressedOk)
	{
		OutChosenClass = PickerDialog->ChosenClass;
		bOutCreateEmpty = PickerDialog->bCreateEmpty;
		return true;
	}

	OutChosenClass = nullptr;
	bOutCreateEmpty = false;
	return false;
}

#undef LOCTEXT_NAMESPACE
